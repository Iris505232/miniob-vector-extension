#!/usr/bin/env python3
# -*- coding: utf-8 -*-
from __future__ import annotations
import argparse,csv,json,math,re,shlex,statistics,subprocess,time
from pathlib import Path
ROW_RE=re.compile(r'^\s*(-?\d+)\s*\|')

def run_sql(path,cmd,capture=True):
    start=time.perf_counter()
    with open(path,encoding='utf-8') as f:
        p=subprocess.run(shlex.split(cmd),stdin=f,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding='utf-8',errors='replace')
    out=p.stdout or ''; elapsed=time.perf_counter()-start
    bad_markers = (
        'FAILURE',
        'SQL_SYNTAX',
        'Failed to parse sql'
    )
    if (p.returncode != 0 or
        'Connection has been closed' in out or
        any(marker in out for marker in bad_markers)):
        bad_lines = [
            line for line in out.splitlines()
            if (
                'FAILURE' in line or
                'SQL_SYNTAX' in line or
                'Failed to parse sql' in line or
                'Connection has been closed' in line
            )
        ]

        raise RuntimeError(
            f"执行失败: {path}\n"
            f"obclient返回码: {p.returncode}\n"
            f"检测到的错误行:\n" +
            "\n".join(bad_lines[:20]) +
            f"\n输出开头:\n{out[:1500]}\n"
            f"输出结尾:\n{out[-1500:]}"
        )
    return elapsed,out

def parse_ids(out,topk,qcount):
    ids=[int(m.group(1)) for line in out.splitlines() if (m:=ROW_RE.match(line))]
    need=topk*qcount
    if len(ids)<need: raise ValueError(f'只解析到{len(ids)}个id，预期{need}个，请检查obclient输出格式')
    ids=ids[:need]
    return [ids[i:i+topk] for i in range(0,need,topk)]

def recall(exact,ann,k):
    return statistics.mean(len(set(e)&set(a))/k for e,a in zip(exact,ann))

def timed(path,cmd,repeats):
    ts=[]; first=''
    for i in range(repeats):
        t,o=run_sql(path,cmd,True); ts.append(t)
        if i==0:first=o
    return statistics.mean(ts),statistics.pstdev(ts),first

def write_csv(path,rows,fields):
    with open(path,'w',newline='',encoding='utf-8-sig') as f:
        w=csv.DictWriter(f,fieldnames=fields); w.writeheader(); w.writerows(rows)

def plot_all(rd,scale,params):
    try: import matplotlib.pyplot as plt
    except Exception as e:
        print('跳过画图：',e); return
    if scale:
        x=[r['n'] for r in scale]
        plt.figure(); plt.plot(x,[r['exact_ms'] for r in scale],marker='o',label='Exact'); plt.plot(x,[r['ann_ms'] for r in scale],marker='o',label='IVF_Flat'); plt.xlabel('Number of vectors'); plt.ylabel('Latency per query (ms)'); plt.legend(); plt.tight_layout(); plt.savefig(rd/'scale_latency.png',dpi=200); plt.close()
        plt.figure(); plt.bar([str(v) for v in x],[r['speedup'] for r in scale]); plt.xlabel('Number of vectors'); plt.ylabel('Speedup'); plt.tight_layout(); plt.savefig(rd/'scale_speedup.png',dpi=200); plt.close()
    for exp,key in [('lists','lists'),('probes','probes')]:
        rows=sorted([r for r in params if r['experiment']==exp],key=lambda r:r[key])
        if rows:
            plt.figure(); plt.plot([r[key] for r in rows],[r['ann_ms'] for r in rows],marker='o'); plt.xlabel(key); plt.ylabel('Latency per query (ms)'); plt.tight_layout(); plt.savefig(rd/f'{exp}_latency.png',dpi=200); plt.close()
            plt.figure(); plt.plot([r[key] for r in rows],[r['recall_at_k'] for r in rows],marker='o'); plt.xlabel(key); plt.ylabel('Recall@K'); plt.ylim(0,1.05); plt.tight_layout(); plt.savefig(rd/f'{exp}_recall.png',dpi=200); plt.close()

def main():
    ap=argparse.ArgumentParser(); ap.add_argument('action',choices=['load-scale','bench-scale','load-param-reference','bench-params','all']); ap.add_argument('--generated',default='benchmark_generated'); ap.add_argument('--results',default='benchmark_results'); ap.add_argument('--client-cmd',default='./build_debug/bin/obclient -h 127.0.0.1 -p 6789'); ap.add_argument('--repeats',type=int,default=5); a=ap.parse_args()
    gd=Path(a.generated); rd=Path(a.results); rd.mkdir(parents=True,exist_ok=True)
    m=json.loads((gd/'manifest.json').read_text(encoding='utf-8')); cfg=m['config']; k=int(cfg['top_k']); qn=int(cfg['queries']); scale=[]; params=[]
    if a.action in ('load-scale','all'):
        for x in m['scale']:
            print('[LOAD]',x['exact_table']); run_sql(x['setup_exact'],a.client_cmd,False)
            print('[LOAD]',x['ann_table']); t,_=run_sql(x['setup_ann'],a.client_cmd,False); print('加载+建索引(s)=',round(t,3))
    if a.action in ('bench-scale','all'):
        for x in m['scale']:
            print('[BENCH] N=',x['n']); run_sql(x['warmup_exact'],a.client_cmd,False); run_sql(x['warmup_ann'],a.client_cmd,False)
            te,se,oe=timed(x['queries_exact'],a.client_cmd,a.repeats); ta,sa,oa=timed(x['queries_ann'],a.client_cmd,a.repeats)
            rec=recall(parse_ids(oe,k,qn),parse_ids(oa,k,qn),k); ems=te*1000/qn; ams=ta*1000/qn
            row={'n':x['n'],'exact_ms':ems,'ann_ms':ams,'speedup':ems/ams if ams else math.inf,'recall_at_k':rec,'exact_std_ms':se*1000/qn,'ann_std_ms':sa*1000/qn}; scale.append(row); print(row)
        write_csv(rd/'scale_results.csv',scale,['n','exact_ms','ann_ms','speedup','recall_at_k','exact_std_ms','ann_std_ms'])
    if a.action in ('load-param-reference','all'):
        print('[LOAD] param reference'); run_sql(m['param_reference']['setup'],a.client_cmd,False)
    if a.action in ('bench-params','all'):
        ref=m['param_reference']; run_sql(ref['warmup'],a.client_cmd,False); te,se,oe=timed(ref['queries'],a.client_cmd,a.repeats); exact_ids=parse_ids(oe,k,qn); ems=te*1000/qn
        for x in m['params']:
            print('[PARAM]',x['lists'],x['probes']); build,_=run_sql(x['setup'],a.client_cmd,False); run_sql(x['warmup'],a.client_cmd,False); ta,sa,oa=timed(x['queries'],a.client_cmd,a.repeats); ams=ta*1000/qn; rec=recall(exact_ids,parse_ids(oa,k,qn),k)
            row={'experiment':x['experiment'],'lists':x['lists'],'probes':x['probes'],'index_build_seconds':build,'exact_ms':ems,'ann_ms':ams,'speedup':ems/ams if ams else math.inf,'recall_at_k':rec,'ann_std_ms':sa*1000/qn}; params.append(row); print(row)
        write_csv(rd/'param_results.csv',params,['experiment','lists','probes','index_build_seconds','exact_ms','ann_ms','speedup','recall_at_k','ann_std_ms'])
    plot_all(rd,scale,params)
    print('结果目录：',rd.resolve())
if __name__=='__main__':main()
