"""Development-only Benefit stream. The parent owns the lifetime via stdin."""
import json
import mmap
import os
from pathlib import Path
import re
import shutil
import sys
import threading
import time
import traceback

# Keep stdout a small, newline-framed control channel, including during native imports.
channel = os.fdopen(os.dup(1), 'wb', buffering=0)
os.dup2(2, 1)
stopping = threading.Event()
PIXELS = 640 * 480
STRIDE = 16 + PIXELS * 11
SLOTS = 3


def notify(**event):
    channel.write((json.dumps(event, allow_nan=False) + '\n').encode('ascii'))


def listen():
    # Do not block in CRT read(0) during torch import or ADB process creation.
    # Windows can hold the descriptor lock and stall another runtime user of stdin.
    import ctypes
    import msvcrt
    peek = ctypes.WinDLL('kernel32').PeekNamedPipe
    pipe = ctypes.c_void_p(msvcrt.get_osfhandle(0))
    count = ctypes.c_ulong()
    while not stopping.wait(.04):
        if not peek(pipe, None, 0, None, ctypes.byref(count), None) or count.value:
            stopping.set()
            return


def check(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def main():
    check(not sys.flags.optimize and os.environ.get('RV_TEST_OFFLINE_ONLY') != '1',
          'Live acquisition disabled')
    key = sys.argv[1]
    check(re.fullmatch('[0-9a-f]{32}', key), 'Invalid stream ID')
    threading.Thread(target=listen, daemon=True).start()
    root = Path('F:/Datasets/TMF8829_DualSNR_Split_20261214')
    source = Path('E:/WORK/dToF/tools/dual_snr_round2')
    sys.path.insert(0, str(source))
    from experiment import RUN, sh, rd
    def phase(msg):
        with (root/'preview'/(key+'.log')).open('a', encoding='utf8') as log:
            print(time.strftime('%H:%M:%S'),msg,file=log)
    phase('loading')
    check(RUN == root, 'Unexpected experiment directory')
    manifest = rd(root/'candidate.json')
    check(manifest['model'] == 'Benefit' and manifest['seed'] == 17 and
          manifest['weights_sha'] == '66ad29e9cfa3f1906582f2a5859d3f62688557875bad3166e5705df275116abb' and
          manifest['threshold_sha'] == '647a9f6c29fe844ef836ae9e3e4034bcf022846764151889e20c3b689e0f2a1b' and
          sh(root/'benefit_train.json') == manifest['threshold_sha'] and
          sh(root/'Guard_s17/step12000.pt') == manifest['weights_sha'], 'Benefit checkpoint mismatch')
    for name in ('benchmark.py', 'heads.py', 'learn.py', 'benefit.py', 'candidate.py', 'calibration.py'):
        check(sh(source/name) == manifest['source'][name], 'Changed inference file ' + name)
    import benchmark as bench
    from benchmark import device, live, raster, torch
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from surface import SurfaceBenefit, DERIVED
    from preview_stream import PreviewStream, BRIDGE, BRIDGE_SHA256
    policy_sha = sh(Path(__file__).with_name('surface.py'))
    expected = os.environ.get('DCTS_LIVE_SERIAL')
    if expected:
        check(expected == device.cap.SER, 'Wrong camera selected')
    if stopping.is_set():
        return
    phase("imported")
    bench.preflight()
    live.cv2.setNumThreads(1)
    with torch.no_grad():
        candidate = bench.Candidate('Benefit', 17)
        check(candidate.ck == manifest['weights_sha'], 'Unexpected loaded weights')
        bench.bind(SurfaceBenefit(candidate))
        folder = root/'preview'/'sessions'/key
        folder.mkdir(parents=True, exist_ok=False)
        device.ROOT = folder
        # This private worker runs the lease-bound bridge, not the 110 s benchmark.
        bridge = root/'preview'/BRIDGE
        check(sh(bridge) == BRIDGE_SHA256, 'Invalid Benefit RGB helper')
        shutil.copyfile(bridge, folder/'rgb15tick')
        # Stream.connect verifies the session copy and the uploaded file against
        # the pinned digest and removes only the matching temporary helper.
        device.TICK_BRIDGE = BRIDGE_SHA256
        # The validation adapter is pinned to one serial and calibration release.
        # Bind the lease to this particular boot, also after a power cycle.
        boot = device.cap.shell('cat /proc/sys/kernel/random/boot_id')
        check(re.fullmatch('[0-9a-f-]{36}', boot), 'Unknown boot identity')
        device.cap.BOOT = boot
        phase("checking calibration")
        before = device.snapshot()
        cal = device.optical_contract()
        check(sh(folder/'board_f6/echo_contract.json') == manifest['live_geometry'],
              'Unexpected RGB or ToF calibration')
        check(not raster.kernel.cache_info().currsize, 'Unexpected projection kernel')
        raster.SRC = folder/'board_f6'
        maps = live.camera_map(cal)
        phase("preparing CUDA graphs")
        machine = live.Machine()
        if stopping.is_set():
            return
        phase("opening live streams")
        session = PreviewStream(folder/'stream')
        with mmap.mmap(-1, STRIDE*SLOTS, tagname='Local\\DctsBenefit_'+key) as buf, session.connect():
            last = -1
            count = 0
            recent = time.monotonic()
            while not stopping.is_set():
                check(time.monotonic() - recent < 6, 'No fresh RGB and dual ToF pair')
                frame, pair = session.next_pair(last)
                if not pair:
                    continue
                last, stamp, _, data, _, body = pair
                im = live.transform(data, maps)
                raw = device.decode(body)
                info = machine.infer(im, raw, cal['virtual_f'])
                count += 1
                if count == 1:
                    phase("streaming")
                recent = time.monotonic()
                # Two sequence guards bracket each slot. A slow reader skips overwritten slots.
                start = (count % SLOTS) * STRIDE
                buf[start:start+8] = bytes(8)
                buf.seek(start+8)
                buf.write(machine.depth.numpy())
                buf.write(machine.z.cpu().numpy())
                buf.write(im[12:-12,16:-16].copy())
                check(buf.tell() == start+STRIDE-8, 'Unexpected output dimensions')
                seq = count.to_bytes(8, 'little')
                buf.write(seq)
                buf[start:start+8] = seq
                notify(seq=count, rgb=last, tof=frame.seq, rgb_ns=stamp, tof_ns=frame.ns,
                       tof_status=frame.status, tof_warnings=frame.warnings,
                       accepted=info['accepted'], second=info['slot2'],
                       derived=int((machine.mask.numpy() == DERIVED).sum()),
                       policy='surface_v1', policy_sha=policy_sha,
                       finished_ns=time.perf_counter_ns())
        check(before == device.snapshot(), 'Camera state differs after STOP')
        phase('ToF frames=%d warnings ' % session.seen +
              ' '.join(f'{bits:#04x}={n}' for bits, n in session.observed.items()))
        phase("restored after %d frames" % count)
        notify(stopped=True, frames=count)


if __name__ == '__main__':
    try:
        main()
    except Exception as exc:
        traceback.print_exc()
        adapter = sys.modules.get('preview_stream')
        detail = adapter.error_detail(exc) if adapter else f'{type(exc).__name__}: {exc}'
        notify(error=detail[:512])
        sys.exit(1)
