"""Expand the KCD1 development templates before the mod's normal package substitutions."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent / 'kcd_parts'
MODS = ('kcddlss', 'grassfix', 'kcdperf', 'kcdhdr', 'fcs', 'pwr', 'kcdvoxelgi')


def part(name):
    return (ROOT / name).read_text(encoding='utf-8').rstrip('\n')


def render(mod, source):
    if mod not in MODS:
        raise ValueError(f'Unknown mod {mod}')
    if '@KCD_FINDGAME@' in source:
        source = source.replace('@KCD_FINDGAME@', part('findgame.bat'))
    if '@KCD_COMMON@' in source:
        # Shadows and Planar Water can run from Mods itself and require an Engine folder.
        order = '"$SELF/../.." "$SELF/.." "$SELF"'
        engine = ''
        if mod in ('fcs', 'pwr'):
            order = '"$SELF/../.." "$SELF" "$SELF/.."'
            engine = '[ -n "$(sub "$1" engine)" ] && '
        shell = part('common.sh').replace('@ENGINE_CHECK@', engine).replace('@SELF_ORDER@', order)
        py = f'KCD_MOD = "{mod}"\n' + part('launch_option.py')
        source = source.replace('@KCD_COMMON@', shell.replace('@LAUNCH_OPTION_PY@', py))
    if '@KCD_STEPS@' in source:
        source = source.replace('@KCD_STEPS@', part('steps.sh').replace('@KCD_MOD@', mod))
    if '@KCD_' in source or '@LAUNCH_OPTION_PY@' in source:
        raise ValueError('Unresolved KCD installer template marker')
    return source


if __name__ == '__main__':
    sys.stdout.write(render(sys.argv[1], Path(sys.argv[2]).read_text(encoding='utf-8')))
