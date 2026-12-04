#!/usr/bin/env python3
"""Summarize ArcGlass trial receipts on the TV monotonic clock. Output durations in ms."""
import argparse
import json
import math
from pathlib import Path
from statistics import median


PAGE_EVENTS = ('responseEnd', 'scriptStart', 'dockFocus', 'visible', 'focusedFrame',
               'contentPaint', 'bannersEnd', 'gridEnd', 'previewEnd', 'wallpaperEnd')


def navigation_origin(page, trigger):
    stamp = page['responseClockUs'] / 1000
    request, response = page['requestStart'], page['responseStart']
    if stamp <= 0 or not 0 < request <= response or response - request > 200:
        return None
    return stamp - response - trigger, stamp - request - trigger


def shifted(interval, delta):
    return [round(bound + delta, 1) for bound in interval] if delta else None


def describe(name, receipt):
    final = receipt['result']
    trial = final.get('trial') or {}
    returned = trial.get('returned') or {}
    out = dict(run=name, method=trial.get('home'), triggerToPublish=trial.get('requestMs'),
               foreground=trial.get('foregroundMs'), focusedReceipt=trial.get('focusMs'),
               firstArrow=trial.get('firstArrow'), selection=returned.get('selection'),
               sameDocument=returned.get('sameDocument'), document=returned.get('document'),
               stockReference=trial.get('stockReference'), stock=trial.get('stockConfirmed'),
               mapping=final.get('mappingRestored'), protected=receipt.get('protectedPreserved'),
               reason=final.get('reason'), outcome=trial.get('outcome'),
               passed=trial.get('passed'), youtubeDwellMs=trial.get('youtubeDwellMs'))
    clock = trial.get('clock') or {}
    if 'originMonoMs' not in clock:
        return out
    trigger = clock['originMonoMs']
    if clock.get('kernelUs') is not None:
        trigger = clock['kernelUs'] / 1000
        delta = clock['originMonoMs'] - trigger
        out['kernelToCReadBounds'] = [round(max(0, v), 2) for v in (delta, delta + 1)]
        out['kernelToNode'] = round(clock['handlerMonoMs'] - trigger, 2)
        for key in ('triggerToPublish', 'foreground', 'focusedReceipt'):
            if out[key] is not None:
                out[key] = round(out[key] + delta, 1)
    # A resumed page's initial navigation and first paint precede this input.
    if not returned or returned.get('sameDocument'):
        return out
    pages = [p['page'] for p in trial.get('profiles', []) if p['document'] == returned['document']]
    if not pages:
        return out
    last = pages[-1]
    interval = navigation_origin(last, trigger)
    if not interval:
        return out
    out['navigationOrigin'] = [round(v, 1) for v in interval]
    out['htmlResponseClock'] = round(last['responseClockUs'] / 1000 - trigger, 1)
    for key in PAGE_EVENTS:
        out[key] = shifted(interval, max((p.get(key, 0) for p in pages), default=0))
    for page in pages:
        wall = page.get('wall')
        if wall and wall.get('nextFrame'):
            out['wall'] = dict(name=wall['name'], size=[wall['width'], wall['height']],
                               assigned=shifted(interval, wall['at']),
                               subsequentFrame=shifted(interval, wall['nextFrame']))
            break
    out['viewport'] = [last.get('viewportWidth'), last.get('viewportHeight'), last.get('pixelRatio')]
    out['dockImages'] = [last.get('bannersReady'), last.get('bannerCount')]
    return out


def distribution(values):
    if not values:
        return None
    ordered = sorted(values)
    return dict(n=len(values), median=round(median(ordered), 1),
                p95=ordered[math.ceil(.95 * len(ordered)) - 1], worst=ordered[-1])


def group(rows):
    out = {}
    for key in ('triggerToPublish', 'foreground', 'focusedReceipt'):
        out[key] = distribution([r[key] for r in rows if r.get(key) is not None])
    for key in ('focusedFrame', 'contentPaint'):
        observed = [r[key] for r in rows if r.get(key)]
        out[key] = {'lower': distribution([v[0] for v in observed]),
                    'upper': distribution([v[1] for v in observed])}
    return out


def analyze(path):
    receipt = json.loads(path.read_text())
    final = receipt['result']
    if final.get('mode') not in ('handset-four', 'handset-twenty'):
        return describe(path.parent.name, receipt)
    rounds = json.loads(path.with_name('rounds.json').read_text())
    rows = [describe(f'{path.parent.name}/round-{r["number"]}',
                     {**receipt, 'result': {**final, 'trial': r}}) for r in rounds]
    current = final.get('trial') or {}
    recorded = {r['clock']['kernelUs'] for r in rounds}
    kernel = (current.get('clock') or {}).get('kernelUs')
    partial = None
    if kernel is not None and kernel not in recorded and current.get('returned'):
        partial = describe(path.parent.name + '/interrupted-return', receipt)
    return {'run': path.parent.name, 'completedRounds': len(rows), 'reason': final['reason'], 'partialReturn': partial,
            'stock': (final.get('trial') or {}).get('stockConfirmed'),
            'protected': receipt.get('protectedPreserved'), 'mapping': final.get('mappingRestored'),
            'firstInSession': rows[:1], 'laterInSession': rows[1:], 'allStats': group(rows),
            'laterStats': group(rows[1:])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('receipts', nargs='+', type=Path, help='result.json (keep rounds.json adjacent for series)')
    args = parser.parse_args()
    print(json.dumps([analyze(p) for p in args.receipts], indent=2))


if __name__ == '__main__':
    main()
