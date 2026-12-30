"""Run the shared Steam editor with this mod's backup suffix."""
from pathlib import Path
from runpy import run_path
globals().update(run_path(str(Path(__file__).with_name("kcd_launch.py")),
                          init_globals={"KCD_MOD": "kcddlss"}, run_name=__name__))
