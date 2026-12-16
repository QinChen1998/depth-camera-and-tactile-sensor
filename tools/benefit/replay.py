"""Offline comparison for the normal edition. Does not connect to a device.

Use the same Python runtime and frozen source as preview.py. The input root
contains hand/, wall/, static/, choice.json and the earlier diagnostic masks.
Never use a frozen test split for this check.
"""
import argparse
import json
import os
from pathlib import Path
import sys
import time

HERE = Path(__file__).resolve().parent
SOURCE = Path('E:/WORK/dToF/tools/dual_snr_round2')
sys.path[:0] = [str(HERE), str(SOURCE)]
import experiment as ex
from experiment import sh, rd, RUN, PREVIOUS, np


def save(path, data):
    path.write_text(json.dumps(data, indent=2, allow_nan=False,
                    default=lambda x: x.item()), encoding='utf-8')


def edges(z, y, ref=None, roi=None, small=.005, large=.020):
    """Count new discontinuities only where the prior and valid reference are flat."""
    flat = jumps = 0
    for a, b in [(np.s_[:-1, :], np.s_[1:, :]), (np.s_[:, :-1], np.s_[:, 1:])]:
        ok = np.abs(z[a] - z[b]) <= small
        if roi is not None:
            ok &= roi[a] & roi[b]
        if ref is not None:
            ok &= (ref[a] > 0) & (ref[b] > 0) & (np.abs(ref[a] - ref[b]) <= small)
        flat += int(ok.sum())
        jumps += int((ok & (np.abs(y[a] - y[b]) >= large)).sum())
    return dict(flat=flat, jumps=jumps)


def init(args):
    global torch, cv2, raster, benefit, surface, model, dest, folder, manifest
    folder = args.input.resolve(strict=True)
    dest = folder / 'P1' / args.run
    dest.mkdir(exist_ok=True, parents=True)
    tmp = folder / 'P1' / '_runtime'
    tmp.mkdir(exist_ok=True)
    for k in ('TEMP', 'TMP', 'TMPDIR', 'HF_HOME', 'TORCH_HOME', 'TORCH_EXTENSIONS_DIR',
              'TORCHINDUCTOR_CACHE_DIR', 'TRITON_CACHE_DIR', 'CUDA_CACHE_PATH',
              'MPLCONFIGDIR', 'XDG_CACHE_HOME', 'NUMBA_CACHE_DIR'):
        os.environ[k] = str(tmp)
    os.environ['CUDA_CACHE_DISABLE'] = '1'
    import torch, cv2, raster, benefit, surface
    from candidate import Candidate
    from learn import preflight
    cv2.setNumThreads(1)
    torch.set_num_threads(2)
    manifest = rd(RUN / 'candidate.json')
    assert all(sh(SOURCE / name) == digest for name, digest in manifest['source'].items())
    assert sh(RUN / 'benefit_train.json') == manifest['threshold_sha']
    assert sh(RUN / 'board_f6/echo_contract.json') == manifest['live_geometry']
    assert sh(ex.SRC / 'prior_contract.json') == manifest['prior']
    preflight()
    model = Candidate('Benefit', 17)
    assert model.ck == manifest['weights_sha']
    if args.case in ('live', 'speed'):
        assert not raster.kernel.cache_info().currsize
        raster.SRC = RUN / 'board_f6'
    stamp = dict(case=args.case, geometry=sh(raster.SRC/'echo_contract.json'),
                 policy=sh(HERE/'surface.py'), evaluation=sh(Path(__file__)),
                 checkpoint=model.ck, threshold=manifest['threshold_sha'])
    for fn in dest.glob('*_manifest.json'):
        prev = rd(fn)
        assert all(prev[k] == stamp[k] for k in ('policy', 'evaluation', 'checkpoint', 'threshold')), 'Use a new run directory for changed code'
    save(dest / (args.case + '_manifest.json'), stamp)


def gpu(x):
    return torch.as_tensor(np.ascontiguousarray(x)[None], device='cuda')


def cpu(x):
    return x[0].detach().cpu().numpy()


def variants(rgb, z, raw, focal, offset=(0, 0), controls=False):
    """For diagnosis only, move candidate locations while keeping RGB and input Z fixed."""
    dx, dy = offset
    guide = z
    if dx or dy:
        guide = cv2.warpAffine(z, np.float32([[1, 0, -dx], [0, 1, -dy]]),
                (640, 480), flags=cv2.INTER_NEAREST, borderMode=cv2.BORDER_REPLICATE)
    base, image, r, f = gpu(z), gpu(rgb), gpu(raw), gpu(np.asarray([focal], 'f4'))
    origin = torch.zeros((1, 2), device='cuda', dtype=torch.int32)
    feat, ids, scale = raster.geometry(r, f, gpu(guide) if guide is not z else base, origin)
    if dx or dy:
        def move(t, fill):
            y = torch.full_like(t, fill)
            y[:, dy:, dx:] = t[:, :480-dy, :640-dx]
            return y
        feat, ids = move(feat, 0), move(ids, -1)
    with torch.autocast('cuda', dtype=torch.float16):
        out = model.net(image, base, feat, scale)
    y, idx = benefit.adapt(base, out, ids, feat, model.cfg)
    cz = surface.selected_depth(feat, ids, idx)
    inp = (image, base, r, y, idx, cz, scale, surface.reliability(out, ids, idx), surface.mixed_region(r, ids), feat[..., 6])
    results = {'original': (cpu(y), cpu(idx))}
    if controls:
        for name, options in [('veto', dict(consensus=False, continuous=False)),
                              ('consensus', dict(continuous=False)),
                              ('no_veto', dict(occlusion=False)),
                              ('no_consensus', dict(consensus=False)),
                              ('unprotected', dict(protect=False)),
                              ('no_recovery', dict(recover=False)),
                              ('no_nearby', dict(nearby=False))]:
            results[name] = tuple(map(cpu, surface.reconstruct(*inp, **options)))
    result = surface.reconstruct(*inp)
    results['p1'] = tuple(map(cpu, result))
    after, selected = results['p1']
    assert np.all(np.isfinite(after)) and np.all(after > 0)
    assert np.all(after[selected == -1] == z[selected == -1])
    assert np.all(selected[selected >= 0] == results['original'][1][selected >= 0])
    return results, cpu(cz), cpu(scale)


def counts(ix):
    return dict(direct=int((ix >= 0).sum()), second=int((ix >= 1536).sum()),
                derived=int((ix == -2).sum()))


def stability(frames, stamp):
    """Sparse replay, forward-backward checked motion. No temporal blending."""
    report = []
    for (i, a), (j, b) in zip(frames, frames[1:]):
        g1, g2 = (cv2.cvtColor(s['rgb'], cv2.COLOR_RGB2GRAY) for s in (a, b))
        def flow(x, y):
            return cv2.calcOpticalFlowFarneback(x, y, None, .5, 4, 23, 4, 5, 1.1, 0)
        fw, bw = flow(g1, g2), flow(g2, g1)
        yy, xx = np.indices(g1.shape, dtype='f4')
        x, y = xx + fw[..., 0], yy + fw[..., 1]
        def warp(t):
            return cv2.remap(t, x, y, cv2.INTER_LINEAR)
        # Use a common eligibility mask for all methods, independent of fused depth.
        good = (x > 1) & (y > 1) & (x < 638) & (y < 478)
        good &= (np.linalg.norm(fw + warp(bw), axis=2) < 1.0)
        good &= np.abs(g1.astype('f4') - warp(g2)) < 8
        good &= np.abs(a['mono'] - warp(b['mono'])) < .04
        for tag, region in [('palm', a['palm']), ('finger_bg', a['ring']), ('whole', True)]:
            keep = region & good
            if not keep.any():
                continue
            res = dict(pair=[i, j], ms=(stamp[j]-stamp[i])/1e6, area=tag, n=int(keep.sum()))
            for key in ('mono', 'original', 'p1'):
                error = np.abs(a[key]-warp(b[key]))[keep]*1000.
                res[key] = [float(error.mean()), float(np.percentile(error, 95))]
            report.append(res)
    return report


def real():
    offset = tuple(rd(folder / 'shift.json')['test_offset'])
    assert offset == (12, 51)
    detail = {}
    frames = []
    for name in ['hand', 'wall', 'static']:
        info = rd(folder / name / 'pairs.json')
        assert info['geometry'] == manifest['live_geometry'] and info['model'] == model.ck
        for i, rec in enumerate(info['records']):
            if 'saved' not in rec:
                continue
            path = folder / name / rec['saved']
            assert sh(path) == rec['sha'] and rec['F_geom'] == 6
            a = np.load(path, allow_pickle=False)
            rgb, z, raw, f = a['rgb'][12:-12, 16:-16], a['prior'], a['raw'], float(a['f'])
            assert f == 464. and raw.shape == (2, 32, 48, 3)
            key = name + '_%03d' % i
            diag = name == 'hand' and i in (35, 43, 50, 65, 80, 85)
            if diag:
                ref = np.load(folder / ('pair_%03d_ablation.npz' % i))
                roi = ref['ring']
                palm = np.zeros_like(roi)
                palm[317:382, 362:443] = True
                palm &= z < .55
            if name == 'wall':
                region = np.zeros_like(z, bool)
                region[120:275, 150:500] = True
            for off in ([(0, 0), offset] if diag else [(0, 0)]):
                results, cz, scale = variants(rgb, z, raw, f, off, controls=True)
                suffix = '_shift' if off != (0, 0) else ''
                old = ref['shift'] if suffix else a['fused']
                idx = ref['shift_id'] if suffix else a['selected']
                assert np.array_equal(results['original'][1], idx)
                assert np.allclose(results['original'][0], old, atol=.00001, rtol=1.e-5)
                tab = {}
                for mode, (y, ix) in results.items():
                    row = dict(**counts(ix), **edges(z, y))
                    if diag:
                        area = roi & (y < z - .30)
                        row.update(palm=edges(z, y, roi=palm, small=.002, large=.005),
                                   palm_direct=int(((ix >= 0) & palm).sum()),
                                   palm_effective=int(((ix != -1) & palm).sum()),
                                   palm_median_mm=float(1000*np.median(y[palm])),
                                   air=int(roi.sum()), leaks=int(area.sum()),
                                   full_pull=int(((z >= 1.8) & (y < z-.30)).sum()),
                                   intermediate=int((area & (y > .65) & (y < 1.8)).sum()))
                    if name == 'wall':
                        row.update(wall=edges(z, y, roi=region, small=.01, large=.20),
                                   wall_applied=int(((ix != -1) & region).sum()),
                                   wall_pull_mm=float(np.mean(z[region]-y[region])*1000))
                    tab[mode] = row
                detail[key + suffix] = tab
                if diag or name == 'wall':
                    np.savez_compressed(dest / (key+suffix+'.npz'), candidate=cz, scale=scale,
                        **{k: v[0] for k,v in results.items()}, selected=results['p1'][1])
                if diag and not suffix:
                    frames.append((i, dict(rgb=rgb, mono=z, original=old, p1=results['p1'][0],
                                          palm=palm, ring=roi)))
                if diag or name == 'wall':
                    print(key + suffix, [(x.get('leaks'),x.get('palm', x.get('wall'))['jumps'],
                                         x.get('palm_direct',x.get('wall_applied'))) for x in tab.values()])
        if name == 'hand':
            save(dest/'stability.json', stability(frames, [s['rgb_ns'] for s in info['records']]))
    save(dest/'live.json', detail)


def simulated():
    split = 'train'
    rows = [x for x in ex.rows() if x['split'] == split]
    assert ex.digest([x['id'] for x in rows]) == rd(PREVIOUS/'packed'/(split+'.json'))['order']
    db = ex.arrays(split)
    picks = rd(folder/'choice.json')['ids']
    old_data = {x['index']: x for x in rd(folder/'training_frames.json')}
    records = []
    for i in picks:
        z, rgb = db['prior'][i], db['rgb'][i,12:-12,16:-16]
        ref, raw, f = db['ref'][i], db['raw'][i,0], float(db['f'][i,0])
        valid = ref > 0
        near = ((ref > 0) & (ref < .8)).astype('u1')
        far = (cv2.dilate(near, np.ones((23,23), 'u1')) > 0) & (ref > 1.6)
        variants_, _, _ = variants(rgb, z, raw, f)
        base = np.abs(z-ref)
        record = dict(index=i, domain=rows[i]['domain'], group=rows[i]['group'], frame=rows[i]['id'],
                      valid=int(valid.sum()), far_edge=int(far.sum()), prior_mae=1000*float(base[valid].mean()))
        for name, (y, ix) in variants_.items():
            err = np.abs(y-ref)
            harm = (err-base > np.maximum(.010, .01*ref)) & valid
            record[name] = dict(mae=1000*float(err[valid].mean()), harm=int(harm.sum()),
                                far_harm=int((harm & far).sum()), **counts(ix), **edges(z,y,ref=ref))
        assert old_data[i]['id'] == record['frame']
        assert abs(old_data[i]['mae'] - record['original']['mae']) < .01
        if (folder/('example_%04d.npz' % i)).exists():
            np.savez_compressed(dest/('train_%04d.npz' % i), depth=variants_['p1'][0], mask=variants_['p1'][1])
        records.append(record)
    save(dest/(split+'.json'), records)
    for domain in ['d405','hypersim','nyu']:
        rows_ = [e for e in records if e['domain']==domain]
        print(domain, len(rows_), 'mono',np.mean([v['prior_mae'] for v in rows_]))
        for k in ['original','p1']:
            print(k, 'MAE, harm%, new edges, far harm, direct, derived, slot2',
                  np.mean([v[k]['mae'] for v in rows_]),np.mean([100*v[k]['harm']/v['valid'] for v in rows_]),
                  [sum(v[k][field] for v in rows_) for field in ('jumps','far_harm','direct','derived','second')])


def validation():
    """Evaluate BOTH frozen development profiles, not the final test set."""
    import measure
    from online import capture
    assert sh(ex.SRC/'qa_two_surfaces.jsonl') == rd(ex.SRC/'qa_two_surfaces.json')['detail']
    assert sh(SOURCE/'measure.py') == manifest['source']['measure.py']
    db = ex.arrays('val')
    rows = [x for x in ex.rows() if x['split'] == 'val']
    assert len(rows) == 1195 and ex.digest([r['id'] for r in rows]) == rd(PREVIOUS/'packed/val.json')['order']
    older = rd(RUN/'validation/repeat17/summary.json')
    zones = {(r['domain'], r['id']): r['supported_flat_zone'] for r in
             map(json.loads, (ex.SRC/'qa_two_surfaces.jsonl').read_text(encoding='utf8').splitlines())
             if r['split'] == 'val'}

    class Paired(measure.Measure):
        def __init__(self):
            self.names = ['Mono', 'Benefit', 'Veto', 'Consensus', 'NoVeto', 'NoConsensus',
                          'Unprotected', 'Uniform', 'NoSecond', 'NoRecovery', 'NoNearby', 'P1']
            c = rd(ex.SRC/'echo_contract.json')
            self.r = torch.tensor(c['R'], device='cuda', dtype=torch.float32)
            self.t = torch.tensor(c['t_m'], device='cuda', dtype=torch.float32)
            y, x = torch.meshgrid(torch.arange(480, device='cuda'), torch.arange(640, device='cuda'), indexing='ij')
            self.x, self.y = x-319.5, y-239.5

        def forward(self, rgb, z, raw, f):
            origins = torch.zeros((1,2), dtype=torch.int32, device='cuda')
            feat, ids, scale = raster.geometry(raw, f, z, origins)
            with torch.autocast('cuda', dtype=torch.float16):
                out = model.net(rgb, z, feat, scale)
            y, ix = benefit.adapt(z, out, ids, feat, model.cfg)
            cz = surface.selected_depth(feat, ids, ix)
            reliability = surface.reliability(out, ids, ix)
            multi = surface.mixed_region(raw, ids)
            core = (rgb, z, raw, y, ix, cz, scale, reliability, multi, feat[..., 6])
            fn = surface.reconstruct
            one = raw.clone()
            one[:, 1] = 0
            pred = {
                'Mono': (z, torch.full_like(ix, -1)),
                'Benefit': (y, ix),
                'Veto': fn(*core, consensus=False, continuous=False),
                'Consensus': fn(*core, continuous=False),
                'NoVeto': fn(*core, occlusion=False),
                'NoConsensus': fn(*core, consensus=False),
                'Unprotected': fn(*core, protect=False),
                'Uniform': fn(*core[:7], torch.ones_like(z), *core[8:]),
                'NoSecond': surface.SurfaceBenefit(model)(rgb, z, one, f),
                'NoRecovery': fn(*core, recover=False),
                'NoNearby': fn(*core, nearby=False),
                'P1': fn(*core),
            }
            # A propagated estimate has code -2. Unchanged -1 is the only
            # exact fallback. No negative code counts as a measured peak.
            empty = {k: sel == -1 for k, (depth, sel) in pred.items()}
            empty['Benefit'] = (ids < 0).all(-1)
            empty['Mono'] = torch.ones_like(z, dtype=torch.bool)
            self.diag = pred
            return pred, empty, ids, feat[..., 6]

    ev = Paired()
    rgb, z, ref, f = [gpu(db[key][0]) for key in ('rgb','prior','ref','f')]
    raw, qa = [gpu(db[key][0,0]) for key in ('raw','qa')]
    support = torch.zeros(1536,dtype=torch.bool,device='cuda')

    def evaluate():
        values, checks, counts_, picks = ev.calculate(rgb[:,12:-12,16:-16], z, raw, f, ref, support, qa)
        flat = []
        for dim in (1,2):
            ends = ref.narrow(dim,0,ref.shape[dim]-1) > 0
            ends = ends & (ref.narrow(dim,1,ref.shape[dim]-1) > 0)
            flat.append(ends & (torch.diff(ref,dim=dim).abs() <= .005) & (torch.diff(z,dim=dim).abs() <= .005))
        extra = []
        for name in ev.names:
            y, k = ev.diag[name]
            jumps = sum(((torch.diff(y,dim=d).abs() >= .020) & flat[d-1]).sum() for d in (1,2))
            extra.append(torch.stack([jumps, (k == -2).sum(), (k >= 0).sum(), (k >= 1536).sum()]))
        return values, checks, counts_, picks, torch.stack(extra)

    runner = capture(evaluate)
    for j, tag in enumerate(measure.TAGS):
        results = []
        for i, row in enumerate(rows):
            for buf, name in [(rgb,'rgb'),(z,'prior'),(ref,'ref'),(f,'f'),(raw,'raw'),(qa,'qa')]:
                v = db[name][i,j] if name in ('raw','qa') else db[name][i]
                buf[0].copy_(torch.from_numpy(v), non_blocking=True)
            mask = np.zeros(1536, bool)
            mask[zones.get((row['domain'], row['id']), {}).get(tag, [])] = True
            support.copy_(torch.from_numpy(mask), non_blocking=True)
            values, checks, pop, hits, extra = runner()
            assert not checks.any().item() and torch.isfinite(values).all().item()
            results.append(dict(id=row['id'], group=row['group'], domain=row['domain'], counts=pop.tolist(),
                                values=values.tolist(), picks=hits.tolist(), diagnostics=extra.tolist()))
            if not i % 300:
                print(tag,i)
        summary = measure.aggregate(results,ev.names)
        assert summary['counts'] == older[tag]['counts']
        scores = summary['scores']['macro']
        for field in ['MAE_mm','mixed_supported_mm','edge_mm','harm_pct','harm_on_mixed_pct']:
            assert abs(scores['Benefit'][field]-older[tag]['scores']['macro']['Benefit'][field])<.003
        totals = np.sum([x['diagnostics'] for x in results], axis=0)
        summary['diagnostics'] = dict(zip(ev.names,totals.tolist()))
        summary['metrics'] = measure.METRICS
        summary['order'] = ev.names
        summary['columns'] = ['flat_jumps', 'derived_pixels', 'direct_pixels', 'slot2_pixels']
        summary['records'] = results
        save(dest/(tag+'.json'), summary)
        for i, name in enumerate(ev.names):
            print(tag,name,*[round(scores[name][k],3) for k in
                  ('MAE_mm','mixed_supported_mm','harm_pct','harm_on_mixed_pct','edge_mm')],totals[i,0])


def speed():
    """Host-only NV12 / native packet replay, including CUDA graph and host copies."""
    import benchmark as bench
    from benchmark import live, device
    cal = rd(RUN/'board_f6/echo_contract.json')
    maps = live.camera_map(cal)
    pairs = []
    for kind in ['hand','wall','static']:
        for rec in rd(folder/kind/'pairs.json')['records']:
            if 'saved' not in rec:
                continue
            a = np.load(folder/kind/rec['saved'], allow_pickle=False)
            pairs.append((a['nv12'].tobytes(), a['tof_wire'].tobytes(), a['prior'], a['fused']))
    stats = {}
    for key, candidate in [('original',model),('p1',surface.SurfaceBenefit(model))]:
        bench.bind(candidate)
        machine = live.Machine()
        wall, fuse = [], []
        diffs = []
        for n in range(-len(pairs), 140):
            src, body, cached, previous = pairs[n % len(pairs)]
            start = time.perf_counter()
            im = live.transform(src, maps)
            raw = device.decode(body)
            info = machine.infer(im, raw, cal['virtual_f'])
            y, ix = machine.depth.numpy()[0], machine.mask.numpy()[0]
            z = cpu(machine.z)
            _ = (np.count_nonzero(ix == -2), z.tobytes(), y.tobytes(), im[12:-12,16:-16].tobytes())
            cost = 1000*(time.perf_counter()-start)
            if n >= 0:
                wall.append(cost)
                fuse.append(info['fusion_ms'])
                continue
            assert np.allclose(z, cached, atol=1.e-4, rtol=1.e-4)
            if key == 'original':
                assert np.allclose(previous, y, atol=.001, rtol=.001)
            else:
                pred, sel = candidate(machine.rgb[:,12:-12,16:-16], machine.z, machine.raw, machine.f)
                diffs.append([float(np.mean(np.abs(cpu(pred)-y))),float(np.mean(cpu(sel)!=ix))])
        if diffs:
            assert np.max(diffs,axis=0)[0] < 1.e-4 and np.max(diffs,axis=0)[1] < .001
        stats[key] = dict(n=len(wall), replay_mean_fps=1000/np.mean(wall),
                          wall_ms_p50_p95_p99=np.percentile(wall,[50,95,99]).tolist(),
                          fusion_ms_p50_p95_p99=np.percentile(fuse,[50,95,99]).tolist(),
                          graph_checks=diffs, gpu=torch.cuda.get_device_name())
        print(key,stats[key]['replay_mean_fps'],stats[key]['wall_ms_p50_p95_p99'],stats[key]['fusion_ms_p50_p95_p99'])
        del machine
    save(dest/'speed.json', stats)


if __name__ == '__main__':
    arg = argparse.ArgumentParser()
    arg.add_argument('input', type=Path)
    arg.add_argument('case', choices=['live', 'train', 'val', 'speed'])
    arg.add_argument('--run', default='baseline')
    opt = arg.parse_args()
    assert opt.run.isalnum() and not sys.flags.optimize
    init(opt)
    with torch.no_grad():
        if opt.case == 'live':
            real()
        elif opt.case == 'speed':
            speed()
        elif opt.case == 'val':
            validation()
        else:
            simulated()
