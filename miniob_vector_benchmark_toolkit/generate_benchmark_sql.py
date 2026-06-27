#!/usr/bin/env python3
# -*- coding: utf-8 -*-
from __future__ import annotations
import argparse, json
from pathlib import Path
import numpy as np

def vec(v):
    return '[' + ','.join(f'{float(x):.6f}' for x in v) + ']'

def make_data(n, dim, clusters, seed):
    rng=np.random.default_rng(seed)
    centers=rng.uniform(-20,20,size=(clusters,dim)).astype(np.float32)
    labels=rng.integers(0,clusters,size=n)
    data=centers[labels]+rng.normal(0,1,size=(n,dim)).astype(np.float32)
    return data, centers

def make_queries(centers, q, seed):
    rng=np.random.default_rng(seed)
    labels=rng.integers(0,len(centers),size=q)
    return centers[labels]+rng.normal(0,1,size=(q,centers.shape[1])).astype(np.float32)

def write_setup(path, table, data, index=None):
    with open(path,'w',encoding='utf-8') as f:
        f.write(f'CREATE TABLE {table}(id INT, embedding VECTOR({data.shape[1]}));\n')
        for i,v in enumerate(data,1):
            f.write(f"INSERT INTO {table} VALUES({i}, STRING_TO_VECTOR('{vec(v)}'));\n")
        if index:
            lists,probes=index
            f.write(f'CREATE VECTOR INDEX idx_{table}_vec ON {table}(embedding) WITH (distance=l2_distance, type=ivfflat, lists={lists}, probes={probes});\n')

def write_queries(path, table, queries, topk):
    with open(path,'w',encoding='utf-8') as f:
        for q in queries:
            f.write("SELECT id, DISTANCE(embedding, STRING_TO_VECTOR('"+vec(q)+"'), 'L2_DISTANCE') AS dis "+f'FROM {table} ORDER BY dis ASC LIMIT {topk};\n')

def write_explain(path, table, q, topk):
    Path(path).write_text("EXPLAIN SELECT id, DISTANCE(embedding, STRING_TO_VECTOR('"+vec(q)+"'), 'L2_DISTANCE') AS dis "+f'FROM {table} ORDER BY dis ASC LIMIT {topk};\n',encoding='utf-8')

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('--out',default='benchmark_generated')
    ap.add_argument('--dim',type=int,default=32)
    ap.add_argument('--queries',type=int,default=100)
    ap.add_argument('--top-k',type=int,default=10)
    ap.add_argument('--seed',type=int,default=20260627)
    ap.add_argument('--sizes',default='1000,5000,10000,20000')
    ap.add_argument('--scale-lists',type=int,default=50)
    ap.add_argument('--scale-probes',type=int,default=5)
    ap.add_argument('--param-n',type=int,default=10000)
    ap.add_argument('--lists-values',default='10,20,50,100')
    ap.add_argument('--probes-values',default='1,2,5,10,20')
    ap.add_argument('--fixed-lists',type=int,default=50)
    ap.add_argument('--fixed-probes',type=int,default=5)
    ap.add_argument('--clusters',type=int,default=20)
    a=ap.parse_args()
    out=Path(a.out); out.mkdir(parents=True,exist_ok=True)
    sizes=[int(x) for x in a.sizes.split(',')]
    lv=[int(x) for x in a.lists_values.split(',')]
    pv=[int(x) for x in a.probes_values.split(',')]
    m={'config':vars(a)|{'sizes':sizes,'lists_values':lv,'probes_values':pv},'scale':[],'params':[]}
    cleanup=[]
    for n in sizes:
        data,centers=make_data(n,a.dim,min(a.clusters,max(2,n//20)),a.seed+n)
        qs=make_queries(centers,a.queries,a.seed+100000+n)
        et,at=f'sx_{n}',f'sa_{n}'; cleanup += [et,at]
        se,sa=out/f'setup_{et}.sql',out/f'setup_{at}.sql'
        qe,qa=out/f'queries_{et}.sql',out/f'queries_{at}.sql'
        we,wa=out/f'warmup_{et}.sql',out/f'warmup_{at}.sql'
        ee,ea=out/f'explain_{et}.sql',out/f'explain_{at}.sql'
        write_setup(se,et,data); write_setup(sa,at,data,(a.scale_lists,a.scale_probes))
        write_queries(qe,et,qs,a.top_k); write_queries(qa,at,qs,a.top_k)
        write_queries(we,et,qs[:10],a.top_k); write_queries(wa,at,qs[:10],a.top_k)
        write_explain(ee,et,qs[0],a.top_k); write_explain(ea,at,qs[0],a.top_k)
        m['scale'].append({'n':n,'exact_table':et,'ann_table':at,'setup_exact':str(se),'setup_ann':str(sa),'queries_exact':str(qe),'queries_ann':str(qa),'warmup_exact':str(we),'warmup_ann':str(wa),'explain_exact':str(ee),'explain_ann':str(ea)})
    data,centers=make_data(a.param_n,a.dim,min(a.clusters,max(2,a.param_n//20)),a.seed+777)
    qs=make_queries(centers,a.queries,a.seed+888)
    rt=f'pref_{a.param_n}'; cleanup.append(rt)
    sr,qr,wr=out/f'setup_{rt}.sql',out/f'queries_{rt}.sql',out/f'warmup_{rt}.sql'
    write_setup(sr,rt,data); write_queries(qr,rt,qs,a.top_k); write_queries(wr,rt,qs[:10],a.top_k)
    m['param_reference']={'table':rt,'setup':str(sr),'queries':str(qr),'warmup':str(wr)}
    combos=[]
    for x in lv: combos.append((x,a.fixed_probes,'lists'))
    for x in pv:
        if (a.fixed_lists,x) not in [(p[0],p[1]) for p in combos]: combos.append((a.fixed_lists,x,'probes'))
    for lists,probes,exp in combos:
        t=f'p_l{lists}_p{probes}'; cleanup.append(t)
        s,q,w,e=out/f'setup_{t}.sql',out/f'queries_{t}.sql',out/f'warmup_{t}.sql',out/f'explain_{t}.sql'
        write_setup(s,t,data,(lists,probes)); write_queries(q,t,qs,a.top_k); write_queries(w,t,qs[:10],a.top_k); write_explain(e,t,qs[0],a.top_k)
        m['params'].append({'experiment':exp,'lists':lists,'probes':probes,'table':t,'setup':str(s),'queries':str(q),'warmup':str(w),'explain':str(e)})
    with open(out/'cleanup_all.sql','w',encoding='utf-8') as f:
        for t in cleanup: f.write(f'DROP TABLE {t};\n')
    (out/'manifest.json').write_text(json.dumps(m,ensure_ascii=False,indent=2),encoding='utf-8')
    print('生成完成：',out.resolve())
if __name__=='__main__': main()
