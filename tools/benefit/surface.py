"""Conservative, single-frame residual reconstruction for frozen Benefit.

All depths below are optical camera Z in metres, except the native returns
in neighbourhood_support and mixed_region, which are radial metres. No RGB or ToF offset.
"""
import torch
import torch.nn.functional as F

MONOCULAR = -1
DERIVED = -2  # same-surface correction, never a measured return ID
ZONES = 48 * 32
STEPS = (1, 2, 4, 8, 16, 8, 4, 2, 1)


def usable(raw):
    """Match the filtering of native measurements in the F6 rasterizer."""
    r, snr, valid = raw.unbind(-1)
    return (valid > .5) & torch.isfinite(r) & (r > .012) & (snr >= 6) & (snr <= 255)


def neighbourhood_support(raw):
    """Count distinct adjacent zones with a compatible return, not pixels.

    A second return can match either slot in each adjacent zone. Central
    duplicates, invalid SNR and empty slots never constitute extra evidence.
    """
    r, ok = raw[..., 0], usable(raw)
    r = torch.where(ok, r, 0.)
    b, peaks, h, w = r.shape
    tiles = F.unfold(r, 3, padding=1).reshape(b, peaks, 9, h, w)
    adjacent = torch.cat((tiles[:, :, :4], tiles[:, :, 5:]), dim=2)
    distance = r[:, :, None, None]
    neighbour = adjacent[:, None]
    same = (neighbour > 0) & ((distance - neighbour).abs() <= .025 + .13 * distance)
    n = same.any(2).sum(2)
    return torch.where(ok, n, 0)


def surface_links(rgb, z):
    """A long step is legal only if *every* adjacent link is open."""
    guide = rgb.float().permute(0, 3, 1, 2)
    links = {}
    for axis in (-1, -2):
        other = z.roll(-1, axis)
        contrast = (guide - guide.roll(-1, axis)).abs().amax(1)
        tolerance = torch.where(contrast >= 36, .025, .065)
        link = (other - z).abs() <= torch.minimum(z, other) * tolerance
        link.narrow(axis, z.size(axis) - 1, 1).fill_(False)
        for step in (1, 2, 4, 8, 16):
            links[axis, step] = link
            if step < 16:
                link = link & link.roll(-step, axis)
    return links


def diffuse(rgb, z, delta, weight):
    """Normalised, edge-stopped convolution of log corrections and support.

    Exchange equal flux in both directions. Blocked edges retain their
    mass. A second pass from coarse to fine suppresses dilated-grid steps.
    """
    links = surface_links(rgb, z)
    field = torch.stack((weight * delta, weight), 0)
    for step in STEPS:
        for axis in (-1, -2):
            diff = field.roll(-step, axis) - field
            flux = diff * links[axis, step]
            field = field + .25 * (flux - flux.roll(step, axis))
    moment, support = field.unbind(0)
    # Small unsupported islands fade to exactly zero. Dense support preserves
    # the correction, including on sloping surfaces with a varying prior.
    t = ((support - .05) / .56).clamp(0., 1.)
    confidence = t.square() * (3. - 2. * t)
    return moment / support.clamp_min(.05) * confidence, support


def mixed_region(raw, ids):
    """Detect two-surface measurements without depending on the chosen slot."""
    r, ok = raw[..., 0], usable(raw)
    multi = ok.all(1) & ((r[:, 0] - r[:, 1]).abs() > .025)
    zone = ids.clamp_min(0).long().remainder(ZONES)
    covered = multi.flatten(1).gather(1, zone.flatten(1)).view_as(ids)
    return (covered & (ids >= 0)).any(-1)


def local_max(z, radius=8):
    # Default width is about one projected native footprint.
    k = radius * 2 + 1
    rows = F.max_pool2d(z[:, None], (1, k), 1, (0, radius))
    return F.max_pool2d(rows, (k, 1), 1, (radius, 0)).squeeze(1)


def nearest_gap(depths, z):
    return (depths - z[..., None]).abs().masked_fill(depths <= 0., 1.e6).amin(-1)


def reconstruct(rgb, z, raw, y, selected, candidate_z, scale, reliability, multi, depths, *,
                occlusion=True, consensus=True, continuous=True, protect=True, recover=True,
                nearby=True):
    """Reconstruct camera Z. Keyword switches are for offline ablations only.

    A direct ID denotes an accepted anchor at this pixel. Its correction may
    be regularised. An estimate from neighbours alone is always DERIVED.
    """
    active = selected >= 0
    expected = (scale[:, 0] * scale[:, 1])[:, None, None]
    eligible = active
    if occlusion:
        # Test the actual ray/sphere intersection before a bounded network
        # correction can hide foreground/background disagreement.
        ratio = (candidate_z.clamp_min(1.e-6) / z.clamp_min(1.e-6)).log()
        eligible = active & (ratio.abs() <= 1.46)
        # The robust frame scale itself saturates at +/- log(2).
        tolerance = torch.where(expected.abs() > .68, .81, .56)
        active = eligible & ((ratio - expected).abs() <= tolerance)
    if continuous:
        # A second return alone is not evidence of a boundary in this
        # footprint. In particular, a weak far echo can sit next to a
        # completely displaced hand. Do not copy the pair onto the wall.
        lower = -local_max(-z)
        nearest = depths.masked_fill(depths <= 0., 1.e6).amin(-1)
        wide = depths.amax(-1) > 2. * nearest
        multi = multi & ~(wide & (lower > 1.7 * nearest))
    k = selected.clamp_min(0).flatten(1).long()
    snr = raw[..., 1].flatten(1).gather(1, k).view_as(z)
    if consensus:
        support = neighbourhood_support(raw).flatten(1).gather(1, k).view_as(z)
        weak = (snr < 11) & (candidate_z > .9)
        # A thin object can occupy a single resolved dual-return zone.
        active = active & (multi | (support >= torch.where(weak, 4, 2)))
    if not continuous:
        return torch.where(active, y, z), torch.where(active, selected, MONOCULAR)

    if occlusion:
        local_min = -local_max(-z, radius=64)
    if recover and occlusion and consensus:
        # Large scale errors can be genuine in a solid interior. Recover a
        # measured anchor only when >=6 of 8 other zones support it and no
        # nearer contour is visible within about four projected footprints.
        interior = local_min > .60 * z
        refit = ~active & ~multi & (selected >= 0) & (support >= 6) & interior
        refit &= ((snr >= 14) | (ratio.abs() < .8)) & (ratio.abs() < 1.95)
        y = torch.where(refit, candidate_z, y)
        active = active | refit

    if occlusion and nearby:
        # A weak peak may be genuine, but belong to a closer surface in
        # the neighbourhood. Block it both as a seed and as a direct copy.
        foreground = (local_min < .80 * z) & (local_min * expected.exp() < 1.15 * candidate_z)
        conflict = foreground & (ratio - expected < -.22) & (snr < 25)
        active = active & ~conflict
        eligible = eligible & ~conflict

    if protect:
        # Two independent decisions: can this return spread, and can the
        # original pointwise prediction stand at a possible thin structure?
        # Demand strong evidence to move a prior already on either surface.
        previous = nearest_gap(depths, z)
        precise = previous < (.04 * z).clamp_min(.030)
        trust = ~precise | (reliability > .90)
        active = active & (~multi | trust)
        eligible = eligible & trust

    delta = torch.where(active, (y / z.clamp_min(1.e-6)).log(), 0.)
    field, mass = diffuse(rgb, z, delta, active.float() * (.85 + .15 * reliability))
    applied = mass > .05
    pred = z * field.exp()
    direct = active
    if protect:
        # Revisit a rejected pixel only if propagation now agrees with a
        # measured surface, or a dense flat patch bridges a mixed footprint.
        error = nearest_gap(depths, pred)
        supported = (error < (.025 * pred).clamp_min(.010)) & (error + .01 < previous)
        approved = (selected < 0) & applied & ~precise & supported
        flat = local_max(z) < 1.10 * lower
        bridge = (mass > .48) & flat & wide & ((field - expected).abs() < .18)
        keep = multi & ~bridge & ~approved
        applied = torch.where(keep, eligible, applied)
        pred = torch.where(keep, y, pred)
        direct = active | (keep & eligible)
    ids = torch.where(applied, torch.where(direct, selected, DERIVED), MONOCULAR)
    return torch.where(applied, pred, z), ids


def reliability(out, ids, selected):
    # Confidence and risk refer to THIS chosen slot. Do not blend near and
    # far hypotheses by averaging their distances or their risk scores.
    gate, _, _, risk, _, _ = out
    cost = torch.where(ids == selected[..., None], risk, 0.).sum(-1)
    return gate.sigmoid() * (1. - cost.sigmoid())


def selected_depth(feat, ids, selected):
    distance = feat[..., 6].masked_fill(ids != selected[..., None], 0.).amax(-1)
    return torch.where(selected >= 0, distance, 0.)


class SurfaceBenefit:
    """Wrap one frozen Benefit candidate without modifying its source or state."""

    def __init__(self, candidate):
        if candidate.mode != 'Benefit' or candidate.seed != 17:
            raise ValueError('Expected the frozen Benefit seed 17 candidate')
        self.net, self.ck, self.cfg = candidate.net, candidate.ck, candidate.cfg

    def __call__(self, rgb, z, raw, f):
        import raster
        import benefit
        origin = torch.zeros((len(z), 2), dtype=torch.int32, device=z.device)
        feat, ids, scale = raster.geometry(raw, f, z, origin)
        with torch.autocast('cuda', dtype=torch.float16):
            out = self.net(rgb, z, feat, scale)
        y, selected = benefit.adapt(z, out, ids, feat, self.cfg)
        candidate_z = selected_depth(feat, ids, selected)
        return reconstruct(rgb, z, raw, y, selected, candidate_z, scale,
                           reliability(out, ids, selected), mixed_region(raw, ids), feat[..., 6])
