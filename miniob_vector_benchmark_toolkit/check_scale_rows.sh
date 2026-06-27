#!/bin/bash

CLIENT="/root/miniob/build_debug/bin/obclient"

check_rows()
{
  table="$1"
  expected="$2"

  output=$(
    printf "SELECT id, id FROM %s;\nexit;\n" "$table" |
      "$CLIENT" -h 127.0.0.1 -p 6789
  )

  if echo "$output" | grep -q "Connection has been closed\|Failed to connect"; then
    echo "[ERROR] 无法查询 $table，observer 连接异常"
    exit 1
  fi

  actual=$(
    echo "$output" |
      awk -F'|' '
      /^[[:space:]]*[0-9]+[[:space:]]*\|/ {
        count++
      }
      END {
        print count + 0
      }'
  )

  if [ "$actual" -eq "$expected" ]; then
    echo "[PASS] $table：实际=$actual，预期=$expected"
  else
    echo "[FAIL] $table：实际=$actual，预期=$expected"
    exit 1
  fi
}

check_rows sx_1000 1000
check_rows sa_1000 1000
check_rows sx_5000 5000
check_rows sa_5000 5000
check_rows sx_10000 10000
check_rows sa_10000 10000
check_rows sx_20000 20000
check_rows sa_20000 20000
