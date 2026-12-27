"""mesa_edit.py -- how patch_mesa.py and patch_mesa_hasvk.py change Mesa's files: a place that is not there as
expected stops the build."""
import re
import sys


def change(path, *changes):
    """changes: (what is there, what comes in its place), or a third value: how many times it is there."""
    text = open(path).read()
    for old, new, *times in changes:
        wanted = times[0] if times else 1
        if text.count(old) != wanted:
            sys.exit(f'{path}: found {text.count(old)} times instead of {wanted}: {old!r}')
        text = text.replace(old, new)
    open(path, 'w').write(text)
    print('patched:', path)


def function(path, name, new=''):
    """put new in the place of a whole function"""
    text = open(path).read()
    found = list(re.finditer(r'^[\w ]+\n' + name + r'\([^;]*?^}\n', text, re.M | re.S)) or \
        list(re.finditer(r'^[\w ]+\n' + name + r'\(.*?^}\n', text, re.M | re.S))
    if len(found) != 1:
        sys.exit(f'{path}: found {name} {len(found)} times instead of once')
    open(path, 'w').write(text[:found[0].start()] + new.lstrip('\n') + text[found[0].end():])
    print('patched:', path, name)
