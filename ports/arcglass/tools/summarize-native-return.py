#!/usr/bin/env python3
"""Analyze saved finite native-return reports offline; never infer panel timing."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import statistics

CLOCK = 'supervisor-monotonic-since-start'
STAGES = {
    'hostSpawnRequested', 'hostListening', 'homeIntentReceived', 'nativeReleased',
    'foregroundRequested', 'foregroundAccepted', 'foregroundObserved',
    'sdkReady', 'rendererReturned',
}
PHASES = {
    'return_server_startup': ('hostSpawnRequested', 'hostListening'),
    'home_to_native_release': ('homeIntentReceived', 'nativeReleased'),
    'home_to_foreground_request': ('homeIntentReceived', 'foregroundRequested'),
    'foreground_request_to_acceptance': ('foregroundRequested', 'foregroundAccepted'),
    'foreground_request_to_app_observation': ('foregroundRequested', 'foregroundObserved'),
    'app_observation_to_sdk_ready': ('foregroundObserved', 'sdkReady'),
    'foreground_request_to_sdk_ready': ('foregroundRequested', 'sdkReady'),
    'native_release_to_sdk_ready': ('nativeReleased', 'sdkReady'),
    'sdk_ready_to_renderer_return': ('sdkReady', 'rendererReturned'),
    'home_to_sdk_ready': ('homeIntentReceived', 'sdkReady'),
    'home_to_renderer_return': ('homeIntentReceived', 'rendererReturned'),
}
OPERATOR_PHASES = {
    'home_to_native_result_receipt': ('homeIntentReceived', 'nativeResultReceived'),
    'home_to_native_provider_closed_receipt': ('homeIntentReceived', 'nativeProviderClosed'),
    'native_result_to_sdk_ready_receipt': ('nativeResultReceived', 'sdkReady'),
    'sdk_ready_to_renderer_return_receipt': ('sdkReady', 'rendererReturned'),
    'home_to_renderer_return_receipt': ('homeIntentReceived', 'rendererReturned'),
}
SUPPORTED_PROFILES = {
    'native-shell-native-home-trial-v1', 'native-shell-home-key-trial-v1',
    'native-shell-retained-trial-v1', 'native-shell-youtube-trial-v1',
    'native-shell-deck-trial-v1',
}


def integer(value, name):
    if type(value) is not int or not 0 <= value <= 9007199254740991:
        raise ValueError('invalid nonnegative integer ' + name)
    return value


def optional_bool(obj, key):
    if key not in obj:
        return None
    if type(obj[key]) is not bool:
        raise ValueError('invalid boolean ' + key)
    return obj[key]


def one_event(events, name, predicate=lambda e: True):
    matches = [e for e in events if e.get('event') == name and predicate(e)]
    if len(matches) > 1:
        raise ValueError('duplicate ' + name + ' event')
    return matches[0] if matches else None


def event_list(obj):
    rows = obj.get('events', [])
    if not isinstance(rows, list) or len(rows) > 610 or any(not isinstance(e, dict) for e in rows):
        raise ValueError('invalid event stream')
    return rows


def timeline(value):
    if not isinstance(value, dict) or set(value) - STAGES:
        raise ValueError('invalid supervisor return timeline')
    return {k: integer(v, k) for k, v in value.items()}


def merge_marks(sources):
    result = {}
    for source in sources:
        for stage, value in source.items():
            if stage in result and result[stage] != value:
                raise ValueError('conflicting supervisor timing evidence: ' + stage)
            result[stage] = value
    # HTTP request acceptance can arrive after SDK readiness or a frame. It is
    # not a foreground/readiness barrier. Never impose that artificial order.
    for start, end in [*PHASES.values(), ('nativeReleased', 'foregroundRequested'),
                       ('foregroundAccepted', 'foregroundObserved')]:
        if start in result and end in result and result[end] < result[start]:
            raise ValueError('reversed supervisor milestones: ' + start + ' -> ' + end)
    return result


def supervisor_marks(report, guard):
    sources = []
    if 'returnTimeline' in guard:
        sources.append(timeline(guard['returnTimeline']))
    for obj in [report, guard] if report is not guard else [report]:
        marks = {}
        previous = None
        for e in event_list(obj):
            if e.get('event') != 'shell-trial-return-timing':
                continue
            stage = e.get('stage')
            if stage not in STAGES or e.get('clock') != CLOCK:
                raise ValueError('unknown supervisor timing stage/clock')
            if stage in marks:
                raise ValueError('duplicate supervisor timing stage: ' + stage)
            stamp = integer(e.get('monoMs'), stage)
            if previous is not None and stamp < previous:
                raise ValueError('reversed supervisor timing event stream')
            marks[stage] = stamp
            previous = stamp
        sources.append(marks)
    return merge_marks(sources)


def deltas(marks, phases):
    result = {}
    for name, (start, end) in phases.items():
        if start in marks and end in marks:
            if marks[end] < marks[start]:
                raise ValueError('reversed receipt milestones: ' + start + ' -> ' + end)
            result[name] = marks[end] - marks[start]
    return result


def operator_marks(events):
    selectors = {
        'homeIntentReceived': ('native-home-intent', lambda e: True),
        'nativeResultReceived': ('native-home-ended', lambda e: True),
        'nativeProviderClosed': ('shell-trial-worker-closed', lambda e: e.get('worker') == 'native-home-provider' and e.get('code') == 0 and e.get('signal') is None),
        'sdkReady': ('shell-trial-sdk-ready', lambda e: e.get('returning') is True),
        'rendererReturned': ('shell-returned', lambda e: True),
    }
    result = {}
    for stage, (name, predicate) in selectors.items():
        e = one_event(events, name, predicate)
        if e is not None and 'operatorReceiptMonoMs' in e:
            result[stage] = integer(e['operatorReceiptMonoMs'], 'operatorReceiptMonoMs')
    return result


def observation(guard, events, field, event):
    value = guard.get(field)
    streamed = one_event(events, event)
    if value is not None and not isinstance(value, dict):
        raise ValueError('invalid ' + field + ' observation')
    if value is not None and streamed is not None:
        # The operator envelope adds its own receipt field. Compare payloads
        # where both copies expose a field rather than demanding that envelope.
        for k in value.keys() & streamed.keys() - {'operatorReceiptMonoMs'}:
            if value[k] != streamed[k]:
                raise ValueError('conflicting ' + field + ' evidence')
    return value if value is not None else streamed


def same_int(a, b, field, minimum=0):
    if a is None or b is None or field not in a or field not in b:
        return None
    av, bv = integer(a[field], field), integer(b[field], field)
    if av < minimum or bv < minimum:
        raise ValueError('invalid ' + field)
    return av == bv


def renderer_observation(guard, events):
    hidden = observation(guard, events, 'hidden', 'shell-hidden')
    returned = observation(guard, events, 'returned', 'shell-returned')
    result = {
        'same_pid': same_int(hidden, returned, 'pid', 2),
        'same_context': same_int(hidden, returned, 'contextGeneration', 1),
        'texture_uploads_unchanged': same_int(hidden, returned, 'textureUploads'),
        'prepared_once': integer(returned['rendererPrepareCount'], 'rendererPrepareCount') == 1 if returned and 'rendererPrepareCount' in returned else None,
        'hidden_frames_zero': integer(returned['hiddenFrames'], 'hiddenFrames') == 0 if returned and 'hiddenFrames' in returned else None,
    }
    values = result.values()
    result['state'] = 'preserved' if all(v is True for v in values) else 'changed' if any(v is False for v in values) else 'unknown'
    return result


def input_observation(guard, manifest):
    state = guard.get('retainedInputState')
    if state is not None and not isinstance(state, dict):
        raise ValueError('invalid retained input state')
    enabled = manifest.get('retainedInput')
    if enabled is not None and type(enabled) is not bool:
        raise ValueError('invalid retained-input capability')
    if enabled is False and state is not None:
        raise ValueError('retained state conflicts with disabled capability')
    adapter = 'retained' if enabled is True or state is not None else 'fresh'
    mode, usable = 'unknown', None
    if state is not None:
        suspended, blocked = optional_bool(state, 'suspended'), optional_bool(state, 'blocked')
        for k in ('epoch', 'readyEpoch'):
            if k in state and integer(state[k], k) not in (0, 1, 2):
                raise ValueError('invalid retained input epoch')
        declared = state.get('documentRetained')
        if declared is not None and type(declared) is not bool:
            raise ValueError('invalid document retention observation')
        if state.get('readyEpoch') == 2:
            ids = [state.get(k) for k in ('initialDocument', 'currentDocument')]
            if state.get('epoch') != 2 or any(not isinstance(v, str) or not re.fullmatch('[a-f0-9]{32}', v) for v in ids):
                raise ValueError('invalid completed document observation')
            same = ids[0] == ids[1]
            if declared is not same:
                raise ValueError('inconsistent document retention observation')
            mode = 'same-document' if same else 'reloaded-document'
            usable = False if suspended is True or blocked is True else True if suspended is False and blocked is False else None
        elif declared is not None:
            raise ValueError('retention declared before resumed readiness')
        else:
            usable = False
    return {'adapter': adapter, 'document': mode, 'usable': usable}


def release_result(guard, events, manifest):
    r = observation(guard, events, 'nativeResult', 'native-home-ended')
    if r is None:
        return None
    mirrored_prepared = one_event(event_list(guard), 'native-home-prepared')
    prepared = observation({'prepared': mirrored_prepared}, events, 'prepared', 'native-home-prepared')
    provider = manifest.get('nativeProvider', {})
    if not isinstance(provider, dict):
        raise ValueError('invalid native provider manifest')
    expected = provider.get('expectedSends')
    if type(expected) is not int or expected not in (8, 12):
        return None
    numeric = {'phase': 20, 'lastProgressPhase': 20, 'guard': 1, 'errno': 0,
               'childExit': 0, 'childSignal': 0, 'protocolSends': expected,
               'homeRequestsAttempted': 1, 'homeIntents': 1, 'vendorOutputBytes': 0,
               'serviceStopStatus': 0, 'moduleStopStatus': 0}
    yes = ['supported', 'diagnosticComplete', 'resultComplete', 'progressValid',
           'privateRootVerified', 'filterActive', 'denialsVerified', 'debugInitialized',
           'transportEstablished', 'childReaped', 'hostNamespacePreserved',
           'hostRootPreserved', 'registrationPrepared', 'registrationFinished',
           'applicationRegistrationAttempted', 'keyHandlersInstalled',
           'serviceStopReturned', 'moduleStopReturned']
    no = ['expired', 'vendorOutputTruncated', 'appCommandsSent', 'focusRequested', 'inputAccessed']
    valid = (r.get('probe') == 'session-connect' and type(r.get('childPid')) is int and r['childPid'] > 1 and
             all(type(r.get(k)) is int and r[k] == v for k, v in numeric.items()) and
             all(r.get(k) is True for k in yes) and all(r.get(k) is False for k in no))
    if not valid:
        return False
    if prepared is None:
        return None  # Result identity cannot authenticate its own preparation.
    return (type(prepared.get('childPid')) is int and prepared['childPid'] == r['childPid'] and
            type(prepared.get('pid')) is int and prepared['pid'] > 1 and prepared['pid'] != prepared['childPid'] and
            prepared.get('domain') == 'native-csp' and type(prepared.get('symbol')) is int and prepared['symbol'] == 61445)


def build_fingerprint(manifest):
    files = manifest.get('files', [])
    if not isinstance(files, list):
        raise ValueError('invalid manifest files')
    picked = {}
    names = {'client', 'input-host', 'control', 'guard.js', 'host.html'}
    for f in files:
        if not isinstance(f, dict):
            raise ValueError('invalid manifest file')
        name = f.get('name')
        if not isinstance(name, str) or not name or name in picked or not isinstance(f.get('sha256'), str) or not re.fullmatch('[a-f0-9]{64}', f['sha256']):
            raise ValueError('invalid/duplicate build fingerprint file')
        picked[name] = f['sha256']
    if not names <= picked.keys():
        return None
    provider = manifest.get('nativeProvider', {})
    if not isinstance(provider, dict):
        raise ValueError('invalid native provider manifest')
    provider_files = provider.get('files', [])
    if not isinstance(provider_files, list):
        raise ValueError('invalid native provider files')
    for f in provider_files:
        if not isinstance(f, dict) or not isinstance(f.get('name'), str) or not f['name']:
            raise ValueError('invalid native provider file')
        key, value = 'native-provider/' + f['name'], f.get('sha256')
        if key in picked or not isinstance(value, str) or not re.fullmatch('[a-f0-9]{64}', value):
            raise ValueError('invalid/duplicate native provider hash')
        picked[key] = value
    return hashlib.sha256(json.dumps(picked, sort_keys=True).encode()).hexdigest()


def analyze(report, source=None):
    if not isinstance(report, dict) or report.get('profile') not in SUPPORTED_PROFILES:
        raise ValueError('unsupported native-shell report')
    guard = report.get('trial', report if 'returnTimeline' in report else {})
    manifest = report.get('manifest', {})
    if not isinstance(guard, dict) or not isinstance(manifest, dict):
        raise ValueError('invalid nested trial/manifest')
    outer_events, inner_events = event_list(report), event_list(guard)
    events = outer_events if outer_events else inner_events
    marks = supervisor_marks(report, guard)
    operator = operator_marks(outer_events)
    renderer = renderer_observation(guard, events)
    input_state = input_observation(guard, manifest)
    evidence = {
        'wrapper_ok': optional_bool(report, 'ok') if guard is not report else None,
        'guard_ok': optional_bool(guard, 'ok'),
        'stage_files_cleaned': optional_bool(report, 'cleaned'),
        'native_provider_files_cleaned': optional_bool(report, 'nativeProviderCleaned'),
        'helper_restored': optional_bool(report, 'helperRestored'),
        'protected_baseline_preserved': optional_bool(report, 'protectedBaselinePreserved'),
        'native_release_result_valid': release_result(guard, events, manifest),
    }
    restore_required = optional_bool(guard, 'stockHomeRequired')
    restore_requested = optional_bool(guard, 'stockHomeRequested')
    evidence['required_stock_home_request_succeeded'] = (restore_requested if restore_required is True else True if restore_required is False else None)
    evidence['retained_passed_reported'] = optional_bool(guard, 'retainedPassed')
    exit_code = report.get('guardExitCode')
    if exit_code is not None:
        if type(exit_code) is not int:
            raise ValueError('invalid guard exit code')
        evidence['guard_exit_ok'] = exit_code == 0
    else:
        evidence['guard_exit_ok'] = None
    required = [v for k, v in evidence.items() if k not in {'native_release_result_valid', 'native_provider_files_cleaned', 'required_stock_home_request_succeeded', 'retained_passed_reported'}]
    if restore_required is not None:
        required.append(evidence['required_stock_home_request_succeeded'])
    if evidence['retained_passed_reported'] is not None:
        required.append(evidence['retained_passed_reported'])
    if input_state['adapter'] == 'retained':
        required.append(input_state['usable'])
    if report['profile'] in {'native-shell-native-home-trial-v1', 'native-shell-home-key-trial-v1', 'native-shell-retained-trial-v1'}:
        required.append(True if renderer['state'] == 'preserved' else False if renderer['state'] == 'changed' else None)
    if report['profile'] == 'native-shell-native-home-trial-v1':
        required.extend([evidence['native_release_result_valid'], evidence['native_provider_files_cleaned']])
    outcome = 'verified' if all(v is True for v in required) else 'failed' if any(v is False for v in required) else 'incomplete'
    physical = report.get('physicalObservation')
    identity = report.get('remote')
    if identity is not None and (not isinstance(identity, str) or not identity):
        raise ValueError('invalid trial identity')
    provider = report.get('nativeProvider', {})
    if not isinstance(provider, dict) or not isinstance(provider.get('reconciliation', {}), dict):
        raise ValueError('invalid native provider evidence')
    boot = provider.get('reconciliation', {}).get('boot')
    if boot is not None and (not isinstance(boot, str) or not 0 < len(boot) <= 128):
        raise ValueError('invalid boot identity')
    return {
        'trial': identity or source or hashlib.sha256(json.dumps(report, sort_keys=True).encode()).hexdigest(),
        'content_sha256': hashlib.sha256(json.dumps(report, sort_keys=True).encode()).hexdigest(),
        'profile': report['profile'], 'outcome': outcome, 'evidence': evidence,
        'physical_observation_recorded': physical is not None,
        'owner_confirmed_return': physical if type(physical) is bool else None,
        'renderer': renderer, 'input': input_state,
        'build_fingerprint': build_fingerprint(manifest), 'boot': boot,
        'timing': {
            'supervisor': {'clock': CLOCK, 'available': bool(marks), 'milestones_ms': marks, 'metrics_ms': deltas(marks, PHASES)},
            'operator_receipts': {'clock': 'operator-receipt-monotonic', 'available': bool(operator), 'milestones_ms': operator, 'metrics_ms': deltas(operator, OPERATOR_PHASES)},
        },
    }


def distribution(values, comparable):
    values = sorted(values)
    n = len(values)
    return {'n': n, 'median_ms': statistics.median(values) if n else None,
            'p95_ms': values[math.ceil(.95 * n) - 1] if comparable and n >= 30 else None,
            'max_ms': values[-1] if n else None}


def unique_object(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj:
            raise ValueError('duplicate JSON field: ' + key)
        obj[key] = value
    return obj


def summarize(reports):
    rows, identities, hashes = [], set(), set()
    for source, report in reports:
        row = analyze(report, source)
        if row['trial'] in identities or row['content_sha256'] in hashes:
            raise ValueError('duplicate trial report: ' + row['trial'])
        identities.add(row['trial']); hashes.add(row['content_sha256']); rows.append(row)
    grouped = {}
    for row in rows:
        for timing in row['timing'].values():
            if not timing['available']:
                continue
            key = (row['profile'], row['input']['adapter'], row['input']['document'],
                   row['build_fingerprint'] or '', row['boot'] or '', row['outcome'], timing['clock'])
            grouped.setdefault(key, []).append((row, timing))
    groups = []
    for key, samples in sorted(grouped.items()):
        profile, adapter, document, build, boot, outcome, clock = key
        comparable = bool(build and boot)
        metric_names = sorted({name for _, t in samples for name in t['metrics_ms']})
        groups.append({'profile': profile, 'adapter': adapter, 'document': document,
                       'build_fingerprint': build or None, 'boot': boot or None, 'outcome': outcome,
                       'clock': clock, 'trials': len(samples), 'comparable_build_and_boot': comparable,
                       'metrics': {name: {**distribution([t['metrics_ms'][name] for _, t in samples if name in t['metrics_ms']], comparable),
                                          'missing': sum(name not in t['metrics_ms'] for _, t in samples)} for name in metric_names}})
    return {'schema': 1, 'warning': 'Diagnostic software receipts only; not physical button-to-panel latency or native focus proof. Verified means saved software/recovery evidence, not physical acceptance. Failed/incomplete trial evidence is not promoted to success. Clocks, builds, boots and input-document modes are grouped separately.',
            'p95_policy': 'nearest rank; at least30 valid samples with matching recorded build, boot, profile, outcome, clock and document mode',
            'trials': rows, 'groups': groups}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reports', type=Path, nargs='+')
    args = parser.parse_args()
    try:
        reports = []
        for path in args.reports:
            if path.stat().st_size > 2 * 1024 * 1024:
                raise ValueError('report exceeds2MiB budget: ' + str(path))
            reports.append((str(path), json.loads(path.read_text(), object_pairs_hook=unique_object)))
        print(json.dumps(summarize(reports), indent=2, allow_nan=False))
    except (ValueError, TypeError, OSError) as error:
        parser.exit(2, str(error) + '\n')


if __name__ == '__main__':
    main()
