#!/usr/bin/env python3

from pathlib import Path
import re
import sys

if len(sys.argv) != 2:
    print("用法：python3 fix_setup_sql.py <生成目录>")
    raise SystemExit(1)

root = Path(sys.argv[1])

if not root.exists():
    print(f"目录不存在：{root}")
    raise SystemExit(1)

total = 0

for path in root.glob("setup_*.sql"):
    text = path.read_text(encoding="utf-8")

    text, count = re.subn(
        r"(INSERT INTO\s+\w+\s+VALUES\(\s*\d+\s*,\s*)'(\[[^']*\])'(\s*\);)",
        r"\1STRING_TO_VECTOR('\2')\3",
        text
    )

    if not text.rstrip().endswith("exit;"):
        text = text.rstrip() + "\nexit;\n"

    path.write_text(text, encoding="utf-8")
    total += count

for path in root.glob("*.sql"):
    text = path.read_text(encoding="utf-8")

    if not text.rstrip().endswith("exit;"):
        path.write_text(
            text.rstrip() + "\nexit;\n",
            encoding="utf-8"
        )

print(f"修复完成，共恢复 {total} 条向量 INSERT")
