#!/usr/bin/env python3
"""Prepare exact native app bindings from reviewed IDs and an offline app list."""
from pathlib import Path
import argparse
import json
import re

def prepare(apps,mapping,revision):
    if type(revision) is not int or not 0<revision<2**64:raise ValueError('Positive uint64 revision required')
    if type(apps) is not list or len(apps)>256 or type(mapping) is not dict or set(mapping)-{'favorites','apps'}:raise ValueError('Invalid app list/mapping')
    installed=set()
    for app in apps:
        if type(app) is not dict:raise ValueError('Invalid installed app record')
        target=app.get('appId')
        if type(target) is int and 0<=target<2**64:target=str(target)
        if type(target) is not str or not re.fullmatch(r'[A-Za-z0-9_.:-]{1,95}',target) or target in installed:raise ValueError('Invalid or duplicate installed app ID')
        installed.add(target)
    lines=['arcglass-bindings 1','revision '+str(revision)]
    for field,count,kind in [('favorites',6,'favorite'),('apps',11,'app')]:
        entries=mapping.get(field,{})
        if type(entries) is not dict:raise ValueError('Bindings must map explicit slot numbers to exact IDs')
        for index in sorted(entries,key=str):
            if type(index) is not str or not re.fullmatch(r'0|[1-9][0-9]?',index) or int(index)>=count:raise ValueError('Invalid binding slot')
            if field=='apps' and int(index) in (1,2,10):raise ValueError('Sources, Channels and Stock Home are reserved local controls')
            target=entries[index]
            if type(target) is not str or target not in installed:raise ValueError('Binding target must be an exact installed app ID; names/URLs are not accepted')
            lines.append(f'{kind} {index} {target}')
    return '\n'.join(lines)+'\n'

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--apps',type=Path,required=True);p.add_argument('--mapping',type=Path,required=True);p.add_argument('--revision',type=int,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    text=prepare(json.loads(a.apps.read_text()),json.loads(a.mapping.read_text()),a.revision)
    with a.output.open('x') as f:f.write(text)
    print(json.dumps({'output':str(a.output.absolute()),'tvAccess':False,'bindings':len(text.splitlines())-2}))
