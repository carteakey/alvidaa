#!/usr/bin/env python3
"""Summarize explicit ArcGlass benchmark records; never infer panel latency."""
import argparse
import json
import math
from pathlib import Path
import statistics

GROUP = ('implementation', 'environment', 'condition', 'trigger', 'path', 'method', 'clock')
PHASES = {
    'controller_to_handoff': ('controller_received', 'handoff_requested'),
    'controller_to_process': ('controller_received', 'process_created'),
    'controller_to_document': ('controller_received', 'document_created'),
    'document_to_assets_ready': ('document_created', 'assets_ready'),
    'document_to_graphics_ready': ('document_created', 'graphics_ready'),
    'controller_to_first_ui_action': ('controller_received', 'first_ui_action'),
    'controller_to_frame_callback': ('controller_received', 'frame_callback'),
    'controller_to_navigation_check': ('controller_received', 'navigation_checked'),
    'controller_to_stability_check': ('controller_received', 'stability_checked'),
    'physical_to_visible': ('physical_press', 'panel_visible'),
    'physical_to_navigation': ('physical_press', 'panel_navigation_usable'),
    'physical_to_focus_change': ('physical_press', 'panel_focus_changed'),
    'direction_to_focus_change': ('direction_press', 'panel_focus_changed'),
    'exit_to_navigation_check': ('exit_verified', 'navigation_checked'),
}
PANEL = {'physical_press', 'direction_press', 'panel_visible', 'panel_navigation_usable', 'panel_focus_changed'}
SOFTWARE = set().union(*PHASES.values()) - PANEL


def validate(record):
    if not isinstance(record, dict):
        raise ValueError('record must be an object')
    if record.get('schema') != 1:
        raise ValueError('expected schema 1')
    for key in ('trial', *GROUP):
        if not isinstance(record.get(key), str) or not record[key].strip():
            raise ValueError('missing/non-string ' + key)
    if record['method'] not in ('software-monotonic', 'camera-frames'):
        raise ValueError('unknown method')
    if record.get('status') not in ('ok', 'failed', 'timeout'):
        raise ValueError('unknown status')
    if type(record.get('fallback')) is not bool:
        raise ValueError('fallback must be observed true/false')
    fps = record.get('camera_fps')
    if record['method'] == 'camera-frames' and (type(fps) not in (int, float) or not math.isfinite(fps) or fps <= 0):
        raise ValueError('camera_fps required')
    if 'milestones_frames' in record:
        if (record['method'] != 'camera-frames' or 'milestones_ms' in record or
                record.get('frame_rate_mode') != 'constant'):
            raise ValueError('frame indices need one constant-rate camera recording and no millisecond marks')
        frames = record['milestones_frames']
        if not isinstance(frames, dict) or any(type(v) is not int or not 0 <= v <= 2**53-1 for v in frames.values()):
            raise ValueError('milestones_frames must contain nonnegative integer frame indices')
        # Align to the earliest mark before converting to preserve precision on long clips.
        origin = min(frames.values(), default=0)
        marks = {name: (frame - origin) * 1000 / fps for name, frame in frames.items()}
    else:
        marks = record.get('milestones_ms')
    if not isinstance(marks, dict):
        raise ValueError('milestones_ms must be an object')
    allowed = PANEL if record['method'] == 'camera-frames' else SOFTWARE
    for key, value in marks.items():
        if key not in allowed or type(value) not in (int, float) or not math.isfinite(value) or value < 0:
            raise ValueError('invalid or cross-method milestone ' + key)
    residency = record.get('residency', {})
    if not isinstance(residency, dict) or any(v is not None and type(v) is not bool for v in residency.values()):
        raise ValueError('residency observations must be true/false/null')
    if record['path'] == 'warm' and any(v is False for v in residency.values()):
        raise ValueError('destroyed resources must be classified as reconstruction, not warm')
    for start, end in PHASES.values():
        if start in marks and end in marks and marks[end] < marks[start]:
            raise ValueError('reversed milestone order: ' + start + ' -> ' + end)
    return marks


def distribution(values):
    values = sorted(values)
    n = len(values)
    return {'n': n, 'median_ms': statistics.median(values) if n else None,
            # Nearest-rank p95; smaller exploratory samples stay explicitly null.
            'p95_ms': values[math.ceil(.95 * n) - 1] if n >= 30 else None,
            'max_ms': values[-1] if n else None}


def summarize(records):
    groups, seen = {}, set()
    for r in records:
        marks = validate(r)
        # Separate methods can legitimately observe the same trial.
        identity = (r['trial'], r['method'])
        if identity in seen:
            raise ValueError('duplicate trial/method: ' + r['trial'])
        seen.add(identity)
        groups.setdefault(tuple(r[k] for k in GROUP), []).append({**r, 'milestones_ms': marks})
    result = []
    for key, rows in sorted(groups.items()):
        metrics = {}
        for name, (start, end) in PHASES.items():
            values = [r['milestones_ms'][end] - r['milestones_ms'][start] for r in rows
                      if r['status'] == 'ok' and start in r['milestones_ms'] and end in r['milestones_ms']]
            if values:
                metrics[name] = {**distribution(values), 'missing_or_failed': len(rows) - len(values)}
        result.append({**dict(zip(GROUP, key)), 'trials': len(rows),
                       'failures': sum(r['status'] != 'ok' for r in rows),
                       'fallbacks': sum(r['fallback'] for r in rows),
                       'fallback_frequency': sum(r['fallback'] for r in rows) / len(rows),
                       'residency': {name: {state: sum(r.get('residency', {}).get(name) is value for r in rows)
                                           for state, value in [('survived', True), ('lost', False), ('unknown', None)]}
                                     for name in ('renderer', 'document', 'graphics')},
                       'metrics': metrics,
                       'camera_fps': sorted({r['camera_fps'] for r in rows}) if key[-2] == 'camera-frames' else None})
    return {'schema': 1, 'p95_method': 'nearest rank, at least 30 valid metric samples',
            'warning': 'Software observations do not measure physical button-to-panel latency. Missing milestones are not inferred.',
            'groups': result}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('records', type=Path)
    args = parser.parse_args()
    try:
        rows = []
        for line, text in enumerate(args.records.read_text().splitlines(), 1):
            if not text.strip():
                continue
            try:
                r = json.loads(text)
                validate(r)
                rows.append(r)
            except (ValueError, TypeError) as error:
                raise ValueError(f'line {line}: {error}') from error
        print(json.dumps(summarize(rows), indent=2, allow_nan=False))
    except (ValueError, OSError) as error:
        parser.exit(2, str(error) + '\n')


if __name__ == '__main__':
    main()
