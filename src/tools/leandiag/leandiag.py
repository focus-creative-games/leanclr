"""Decode an owner-thread LeanCLR v1 trace. No third-party packages needed."""
import argparse
import json
from pathlib import Path
import struct
import uuid

HEADER = struct.Struct('<8IQ')
RECORD = struct.Struct('<HHIII7Q')
BACKEND = {1: 'interp', 2: 'aot', 3: 'bridge'}
MODES = {1: 'counters', 2: 'stack', 3: 'instrument'}
KINDS = ('', 'start', 'stop', 'frame_begin', 'frame_end', 'marker_name', 'marker_begin',
         'marker_end', 'enter', 'exit', 'handoff', 'symbol', 'node', 'totals', 'loss', 'identity')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def pages(stream):
    session = mode = None
    seq = 0
    while header := stream.read(HEADER.size):
        require(len(header) == HEADER.size, 'partial header')
        magic, version, key, index, count, size, checksum, current, lost = HEADER.unpack(header)
        require(magic == 0x3144434c and version == 1 and size == RECORD.size, 'unsupported trace')
        if session is None:
            session, mode = key, current
        require(session and session == key and mode == current and mode in MODES, 'inconsistent session')
        require(index == seq and 0 < count <= 32, 'missing or invalid page')
        data = stream.read(count * size)
        require(len(data) == count * size, 'partial page')
        actual = 0
        for byte in data:
            actual = (actual * 31 + byte) & 0xffffffff
        require(checksum == actual, 'bad page checksum')
        seq += 1
        for row in RECORD.iter_unpack(data):
            yield mode, lost, row


def decode(stream, keep_events=False):
    nodes, events, markers = [], [], {}
    name = bytearray()
    totals = identity = loss = token = None
    for mode, dropped, row in pages(stream):
        kind, flags, key, parent, detail, *v = row
        require(loss is None, 'unexpected data after footer')
        if kind >= len(KINDS):
            continue
        event = KINDS[kind]
        if event == 'symbol':
            require(key == len(nodes)+1 and len(name) == detail and detail < 512, 'bad symbol')
            require(token is None and identity is None, 'duplicate symbol')
            name.extend(struct.pack('<7Q', *v).split(b'\0', 1)[0])
            require(len(name) < 512, 'symbol too long')
            if flags & 1:
                token = parent
                clipped = bool(flags & 2)
        elif event == 'identity':
            require(key == len(nodes)+1 and token is not None and identity is None, 'bad identity')
            identity = dict(mvid=str(uuid.UUID(bytes_le=struct.pack('<QQ', *v[:2]))),
                            body=parent, probes=detail, handoffs=v[2], resumed_ns=v[3])
        elif event == 'node':
            require(key == len(nodes)+1 and 0 <= parent < key <= 262144 and identity and
                    flags in BACKEND and v[1]+v[2] <= v[0] and v[4] <= v[3] and v[6] <= v[5], 'bad node')
            nodes.append(dict(id=key, parent=parent, token=token, backend=BACKEND[flags],
                              name=name.decode('utf-8', errors='replace'), clipped=clipped,
                              caller_offset=None if detail == 0xffffffff else detail,
                              calls=v[0], errors=v[1], partial=v[2], inclusive_ns=v[3], self_ns=v[4],
                              allocated=v[5], self_bytes=v[6], **identity))
            name.clear()
            token = identity = None
        elif event == 'totals':
            require(totals is None and not name and token is None and v[3] == sum(v[4:]), 'bad totals')
            totals = dict(mode=MODES[mode], session_bytes=key, peak_depth=parent, peak_records=detail,
                          elapsed_ns=v[0], allocated=v[1], collections=v[2], calls=v[3],
                          completed=v[4], errors=v[5], partial=v[6])
        elif event == 'loss':
            require(totals and key == len(nodes) and v[1] == dropped, 'bad footer')
            loss = dict(handoffs=v[0], dropped=v[1], truncated=v[2], unknown=v[3],
                        clock_errors=v[4], heap_used=v[5], heap_size=v[6])
        elif event == 'marker_name':
            require(0 < key <= 65536, 'bad marker')
            markers[key] = struct.pack('<7Q', *v).split(b'\0', 1)[0].decode('utf-8', errors='replace')
        elif keep_events:
            require(len(events) < 1000000, 'event display limit exceeded')
            events.append(dict(event=event, id=key, flags=flags, ns=v[0], value=v[1], allocated=v[2]))
    require(totals and loss, 'incomplete trace, stop and drain the session')
    require(sum(n['calls'] for n in nodes) + loss['unknown'] + loss['truncated'] == totals['calls'],
            'unbalanced call counts')
    recorded = {backend + '_calls': sum(n['calls'] for n in nodes if n['backend'] == backend)
                for backend in BACKEND.values()}
    # This denominator includes only calls seen by probes. Uninstrumented code
    # cannot be inferred from timing gaps or counted as zero-cost execution.
    return dict(summary={**totals, **loss, **recorded}, nodes=nodes, markers=markers, events=events)


def top(nodes):
    methods = {}
    for n in nodes:
        # Never merge different paths on a truncated or unresolved display name.
        ambiguous = n['clipped'] or '?' in n['name']
        key = n['mvid'], n['token'], n['backend'], n['name'], n['id'] if ambiguous else 0
        item = methods.setdefault(key, dict(name=n['name'], backend=n['backend'], calls=0,
                                            self_ns=0, inclusive_ns=0, self_bytes=0, errors=0))
        for field in ('calls', 'self_ns', 'inclusive_ns', 'self_bytes', 'errors'):
            item[field] += n[field]
    return sorted(methods.values(), key=lambda m: (m['self_ns'], m['calls']), reverse=True)


def tree(nodes):
    # The first occurrence of a new callee can be many calls after its parent.
    # Traverse paths explicitly, without recursing on potentially deep input.
    children = {}
    for node in nodes:
        children.setdefault(node['parent'], []).append(node)
    pending = [(n, 0) for n in reversed(children.get(0, []))]
    while pending:
        node, depth = pending.pop()
        yield node, depth
        pending.extend((n, depth+1) for n in reversed(children.get(node['id'], [])))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('trace', type=Path)
    ap.add_argument('view', choices=['summary', 'tree', 'top', 'json'], default='tree', nargs='?')
    ap.add_argument('--events', action='store_true', help='include raw events in JSON')
    args = ap.parse_args()
    try:
        with args.trace.open('rb') as stream:
            data = decode(stream, args.events)
    except (OSError, ValueError) as err:
        ap.error(str(err))
    if args.view == 'json':
        print(json.dumps(data, indent=2))
        return
    s = data['summary']
    print(' '.join(f'{key}={value}' for key, value in s.items()))
    if args.view == 'summary' or not data['nodes']:
        return
    timed = s['mode'] == 'instrument'
    print('  calls errors   self(ns)  total(ns)    self(B) backend method')
    rows = ((n, 0) for n in top(data['nodes'])) if args.view == 'top' else tree(data['nodes'])
    for n, depth in rows:
        indent = '  '*min(depth, 60)
        values = [str(n[k]) if timed else '-' for k in ('self_ns', 'inclusive_ns', 'self_bytes')]
        print(f"{n['calls']:7} {n['errors']:6} {values[0]:>10} {values[1]:>10} {values[2]:>10} "
              f"{n['backend']:>7} {indent}{n['name']}")


if __name__ == '__main__':
    main()
