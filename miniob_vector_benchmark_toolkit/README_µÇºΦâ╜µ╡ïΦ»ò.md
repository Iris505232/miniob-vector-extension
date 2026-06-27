# MiniOB 向量性能实验自动化

## 1. 复制到项目根目录

```bash
cd /root/miniob
cp -r /下载路径/miniob_vector_benchmark_toolkit .
cd miniob_vector_benchmark_toolkit
python3 -m pip install numpy matplotlib
```

## 2. 启动服务端

在终端 1：

```bash
cd /root/miniob
./build_debug/bin/observer -f etc/observer.ini
```

不要使用 `-P cli`，自动测试需要 `obclient` 连接网络服务。

## 3. 先进行小规模冒烟测试

在终端 2：

```bash
cd /root/miniob/miniob_vector_benchmark_toolkit
python3 generate_benchmark_sql.py \
  --out benchmark_quick \
  --sizes 100,500 \
  --param-n 500 \
  --queries 10 \
  --dim 8 \
  --lists-values 5,10 \
  --probes-values 1,2 \
  --scale-lists 10 \
  --scale-probes 2 \
  --fixed-lists 10 \
  --fixed-probes 2

python3 run_benchmarks.py all \
  --generated benchmark_quick \
  --results results_quick \
  --client-cmd "../build_debug/bin/obclient -h 127.0.0.1 -P 6789" \
  --repeats 2
```

## 4. 正式实验

生成正式 SQL：

```bash
python3 generate_benchmark_sql.py --out benchmark_full
```

分步执行：

```bash
python3 run_benchmarks.py load-scale \
  --generated benchmark_full \
  --results results_full \
  --client-cmd "../build_debug/bin/obclient -h 127.0.0.1 -P 6789"

python3 run_benchmarks.py bench-scale \
  --generated benchmark_full \
  --results results_full \
  --client-cmd "../build_debug/bin/obclient -h 127.0.0.1 -P 6789" \
  --repeats 5

python3 run_benchmarks.py load-param-reference \
  --generated benchmark_full \
  --results results_full \
  --client-cmd "../build_debug/bin/obclient -h 127.0.0.1 -P 6789"

python3 run_benchmarks.py bench-params \
  --generated benchmark_full \
  --results results_full \
  --client-cmd "../build_debug/bin/obclient -h 127.0.0.1 -P 6789" \
  --repeats 5
```

## 5. 输出结果

结果在：

```text
results_full/scale_results.csv
results_full/param_results.csv
results_full/scale_latency.png
results_full/scale_speedup.png
results_full/lists_latency.png
results_full/lists_recall.png
results_full/probes_latency.png
results_full/probes_recall.png
```

## 6. 执行计划检查

```bash
../build_debug/bin/obclient -h 127.0.0.1 -P 6789 < benchmark_full/explain_sx_10000.sql
../build_debug/bin/obclient -h 127.0.0.1 -P 6789 < benchmark_full/explain_sa_10000.sql
```

精确表应显示 `TABLE_SCAN`，ANN 表应显示 `VECTOR_INDEX_SCAN`。

## 7. 说明

脚本会自动生成大量单条 INSERT 并通过 SQL 文件批量执行，不需要手工逐条输入。正式配置大约会执行 16 万次插入，建议先跑 quick 版本确认功能，再执行 full 版本。
