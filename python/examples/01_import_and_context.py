"""Minimal example: import package and create a Context.

Run from repo root after installing editable package:
    python python/examples/01_import_and_context.py
"""

import nanoprc_py


def main() -> int:
    print("nanoPRC library version:", nanoprc_py.get_version())
    ctx = nanoprc_py.Context()
    print("Context created:", type(ctx).__name__)
    print("Default exact_geom_quality:", ctx.exact_geom_quality)
    print("A known error code PRC_API_ERROR_PARSER =", nanoprc_py.PRC_API_ERROR_PARSER)
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
