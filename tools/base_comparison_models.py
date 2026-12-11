#!/usr/bin/env python3
"""Prints the --replacement-models settings that CI's byte-for-byte comparisons with the base commit draw: "on off".

A change that redraws the replacement models on purpose leaves them out of those comparisons: while assets/models differs
from the base's copy, this prints only "off", and the replacement-models job shows the change. It lapses by itself once
the change is the base.
"""

import argparse
import filecmp
import os
import pathlib


def same_models(base_tree):
    mine = pathlib.Path(__file__).resolve().parent.parent / 'assets' / 'models'
    base = pathlib.Path(base_tree, 'assets', 'models')
    if not base.is_dir():
        return False
    names = sorted(path.name for path in mine.iterdir())
    if names != sorted(path.name for path in base.iterdir()):
        return False
    return all(filecmp.cmp(mine / name, base / name, shallow=False) for name in names)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('base_tree', help="the base commit's checked-out tree")
    args = parser.parse_args()
    if same_models(args.base_tree):
        print('on off')
        return
    print('off')
    summary = os.environ.get('GITHUB_STEP_SUMMARY')
    if summary:
        with open(summary, 'a', encoding='utf-8') as file:
            file.write('This change redraws the replacement models, so the comparisons with the base drew them off; '
                       'the replacement-models job shows them.\n\n')


if __name__ == '__main__':
    main()
