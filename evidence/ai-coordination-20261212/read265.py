"""Read GCC function and line counters outside the game. No source injection."""
import hashlib,json,subprocess,sys
from collections import Counter,defaultdict
from pathlib import Path
if not __debug__:raise RuntimeError("assertions required")


def sha(f):
    return hashlib.sha256(f.read_bytes()).hexdigest()


def collect(base,gcov):
    root=(base/'source'/'src').resolve()
    inputs=sorted(base.glob('count/CMakeFiles/*/src/*/*.gcda'))
    assert inputs and len(inputs)==len(list((base/'count').rglob('*.gcda')))
    ns,ls,notes=defaultdict(Counter),defaultdict(Counter),{}
    rejected=[]
    for src in inputs:
        path=src.relative_to(base).as_posix()
        state=sha(src)
        assert path not in notes and src.with_suffix('.gcno').is_file()
        result=subprocess.run([gcov,'-j','-t',path],cwd=base,capture_output=True,check=True)
        assert not result.stderr,result.stderr[:320]
        doc=json.loads(result.stdout)
        assert doc['format_version']=='2' and doc['data_file']==path
        assert state==sha(src)
        notes[path]=[state,sha(src.with_suffix('.gcno')),doc['gcc_version']]
        for f in doc['files']:
            p=Path(f['file'])
            if not p.is_absolute():p=Path(doc['current_working_directory'])/p
            if not p.is_relative_to(root):continue
            rel=p.relative_to(root).as_posix()
            assert p.is_file() and '..' not in p.parts
            for record in f['functions']:
                count=record['execution_count']
                assert isinstance(count,int) and count>=0
                k=record['start_line'],record['start_column'],record['end_line'],record['demangled_name']
                ns[rel][k]+=count
            for line in f['lines']:
                if line['count']<0:
                    rejected.append([path,rel,line['line_number'],line['count']])
                    continue
                ls[rel][line['line_number']]+=line['count']
    return {'rejected':rejected,'notes':notes,'files':{name:{'hash':sha(root/name),
                    'functions':[[*key,count]for key,count in sorted(ns[name].items())],
                    'lines':sorted(ls[name].items())}
            for name in sorted(set(ns)|set(ls))}}


if __name__=='__main__':
    directory=Path(sys.argv[1]).resolve()
    result=collect(directory,sys.argv[2])
    with (directory/'gcov.json').open('x',encoding='utf8') as f:
        json.dump(result,f,separators=(',',':'))
    print(len(result['notes']),len(result['files']))
