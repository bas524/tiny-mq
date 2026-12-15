#!/usr/bin/env python3
"""Installed local AEF entry: ./.claude/chain/aef.py status|next|record-decision."""
import argparse
import json
import sys
from pathlib import Path
sys.dont_write_bytecode = True
from workflow_runtime import Runtime


def main(argv=None, runtime=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation',choices=('status','prepare','next','record-decision','verify','resume','archive','provider-probe','request-exception','audit','model-check'))
    parser.add_argument('change',nargs='?')
    parser.add_argument('--decision',help='trusted coordinator JSON file; no model flags')
    parser.add_argument('--reason')
    parser.add_argument('--profile', help='select a check profile when preparing a change')
    parser.add_argument('--actor',default='reviewer')
    parser.add_argument('--target-file', action='append',
                        help='declare exact files when restarting a model-identity conflict through next')
    args=parser.parse_args(argv)
    try:
        if args.profile is not None and args.operation not in ('prepare','model-check'):
            raise ValueError('--profile applies only to prepare or model-check')
        if args.target_file is not None and args.operation != 'next':
            raise ValueError('--target-file applies only to next')
        if args.operation != 'model-check' and not args.change:
            raise ValueError('change is required')
        runtime=runtime or Runtime(Path(__file__).resolve().parents[2], change=args.change, profile=args.profile)
        if args.operation in ('record-decision','request-exception'):
            if not args.decision: raise ValueError('--decision required')
            result=getattr(runtime,args.operation.replace('-','_'))(args.change,json.loads(Path(args.decision).read_text()))
        elif args.operation=='resume':
            result=runtime.resume(args.change,args.reason or '')
        elif args.operation in ('verify','provider-probe'):
            result=getattr(runtime,args.operation.replace('-','_'))(args.change,actor=args.actor)
        elif args.operation=='model-check':
            result=runtime.model_check()
        elif args.operation=='next':
            result=runtime.next(args.change,targets=args.target_file)
        else:
            result=getattr(runtime,args.operation)(args.change)
        print(json.dumps(result,ensure_ascii=False,sort_keys=True));return 0
    except (ValueError,OSError,KeyError) as error:
        print(json.dumps({'state':'blocked','error':str(error)},ensure_ascii=False),file=sys.stderr);return 1


if __name__=='__main__':
    sys.exit(main())
