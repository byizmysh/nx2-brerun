"""Verify an isolated rollback across versions in a new disposable repository."""
from pathlib import Path
import subprocess, sys, tempfile
tool = Path(__file__).resolve().parents[1] / 'tools/changes.py'
with tempfile.TemporaryDirectory() as d:
    p = Path(d)
    def run(*cmd, ok=True, cwd=p):
        result = subprocess.run(cmd, cwd=cwd, text=True, capture_output=True)
        assert (result.returncode == 0) == ok, (cmd, result)
        return result.stdout + result.stderr
    def changes(*args, ok=True, cwd=p):
        return run(sys.executable, tool, *args, ok=ok, cwd=cwd)
    def plan(key, ok=True, cwd=p):
        def snapshot():
            return (run('git','rev-parse','HEAD'), (p/'.git/index').read_bytes(),
                    run('git','--no-optional-locks','status','--porcelain'),
                    set((p/'.git/objects').rglob('*')))
        before = snapshot()
        output = changes('plan',key,ok=ok,cwd=cwd)
        assert before == snapshot()
        return output
    def commit(file, value, message):
        (p/file).write_text(value)
        run('git','add',file)
        run('git','commit','-m',message)
    run('git','init','-q')
    run('git','config','user.name','Local test')
    run('git','config','user.email','test@localhost')
    commit('version','base','base')
    commit('alpha','on','Alpha\n\nChange-Key: alpha')
    commit('version','1','build one')
    commit('beta','on','Beta\n\nChange-Key: beta')
    commit('version','2','build two')
    commit('gamma','on','Gamma\n\nChange-Key: gamma\nNeeds-Change: beta')
    assert 'gamma' in changes('check','beta',ok=False)
    assert 'alpha' in changes('check','alpha')
    (p/'dirty').touch()
    changes('undo','alpha',ok=False)
    assert 'clean index' in plan('beta',ok=False)
    (p/'dirty').unlink()
    changes('undo','alpha')
    assert not (p/'alpha').exists() and (p/'beta').exists() and (p/'gamma').exists()
    assert (p/'version').read_text()=='2' and 'alpha' not in changes('list')
    changes('undo','alpha',ok=False)
    commit('gamma','altered','other work')
    changes('undo','gamma',ok=False)
    assert (p/'gamma').read_text()=='altered' and not run('git','status','--porcelain')
    commit('list', 'one\ntwo\nthree\nfour\nfive\n', 'list base')
    commit('list', 'one\ntwo\nTHREE\nfour\nfive\n', 'Third\n\nChange-Key: third')
    commit('list', 'ONE\ntwo\nTHREE\nfour\nfive\n', 'First\n\nChange-Key: first')
    head=run('git','rev-parse','HEAD')
    assert "Three-way" in changes('check','third')
    assert 'All steps apply cleanly' in plan('third')
    assert run('git','rev-parse','HEAD')==head and not run('git','status','--porcelain')
    changes('undo','third')
    assert (p/'list').read_text()=='ONE\ntwo\nthree\nfour\nfive\n'
    assert 'third' not in changes('list') and 'first' in changes('list')
    commit('list','latest\ntwo\nthree\nfour\nfive\n','same line changed')
    head=run('git','rev-parse','HEAD')
    for action in ('check','undo'):
        changes(action,'first',ok=False)
        assert not run('git','status','--porcelain') and run('git','rev-parse','HEAD')==head
        assert (p/'list').read_text().startswith('latest\n')
    (p/'list').write_text('pair\ntwo\nthree\nfour\nfive\n')
    run('git','add','list')
    commit('second','both','Two files\n\nChange-Key: pair')
    commit('list','latest\ntwo\nthree\nfour\nfive\n','one of two reverted manually')
    assert 'partly undone' in plan('pair',ok=False)
    changes('undo','pair',ok=False)
    assert (p/'second').read_text()=='both' and not run('git','status','--porcelain')
    # Invoke from a subdirectory. Both paths must participate in the same undo.
    sub = p/'child'
    sub.mkdir()
    commit('outside','original\n','base')
    (sub/'inside').write_text('inside')
    run('git','add','child/inside')
    commit('outside','changed\n','Mixed paths\n\nChange-Key: mixed')
    changes('undo','mixed',cwd=sub)
    assert (p/'outside').read_text()=='original\n' and not (sub/'inside').exists()
    sub.mkdir(exist_ok=True)
    (sub/'inside').write_text('inside')
    run('git','add','child/inside')
    commit('outside','changed\n','Another pair\n\nChange-Key: mixed-conflict')
    commit('outside','later\n','independent edit')
    head=run('git','rev-parse','HEAD')
    for action in ('check','undo'):
        changes(action,'mixed-conflict',cwd=sub,ok=False)
        assert run('git','rev-parse','HEAD')==head and not run('git','status','--porcelain')
        assert (sub/'inside').exists() and (p/'outside').read_text()=='later\n'

    # Only the last simulated step has a conflict. The real leaf must survive.
    commit('leaf','on','Leaf\n\nChange-Key: leaf\nNeeds-Change: mixed-conflict')
    failed = plan('mixed-conflict',cwd=sub,ok=False)
    assert 'Checking 2/2: mixed-conflict' in failed and 'outside' in failed
    assert (p/'leaf').exists() and 'leaf' in changes('list')

    # A diamond. Each successive inverse needs its predecessor's simulated tree.
    commit('chain','base','Anchor\n\nChange-Key: anchor')
    commit('chain','left','Left\n\nChange-Key: left\nNeeds-Change: anchor')
    commit('right','on','Right\n\nChange-Key: right\nNeeds-Change: anchor\nNeeds-Change: beta')
    commit('chain','both','Both\n\nChange-Key: both\nNeeds-Change: left\nNeeds-Change: right')
    assert plan('anchor').splitlines()[0]=='Proposed undo order: both -> right -> left -> anchor'
    assert 'left' in changes('undo','anchor',ok=False)
    changes('undo','both')
    assert plan('anchor').splitlines()[0]=='Proposed undo order: right -> left -> anchor'
    for name in ('right','left','anchor'):
        changes('undo',name)
    assert (p/'beta').exists() and not (p/'chain').exists() and not (p/'right').exists()
    commit('cycle-a','a','A\n\nChange-Key: cycle-a\nNeeds-Change: cycle-b')
    commit('cycle-b','b','B\n\nChange-Key: cycle-b\nNeeds-Change: cycle-a')
    assert 'cycle' in plan('cycle-a',ok=False)
    print("Undo plans checked transitive dependencies, cycles and late conflicts without changing the checkout.")
    print("Selective undo preserved later edits, refused conflicts, incomplete results, dependencies, dirty state and repeat undo.")
