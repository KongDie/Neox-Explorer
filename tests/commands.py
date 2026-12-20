"""Regression cases for the common Python object store and independently built clients."""
from pathlib import Path
import gc
import json
import sys
import threading
import weakref

ROOT = Path(sys.argv[2]).resolve()
sys.path[:0] = [str(ROOT/"example"), str(ROOT/"bindings")]
from shared import Marker, attach
from nxe_host import Host
import nxe_objects as api

log = []
def check(value, reason):
    if not value:
        raise AssertionError((reason, log[-10:]))

def error(code, fn):
    try:
        fn()
    except api.ObjectError as exc:
        check(exc.code == code, (str(exc), code))
        return
    raise AssertionError("Expected error %d" % code)

store = api.ObjectStore()
marker, n = attach(store)
check(store.expose("marker", marker, n.parent) is n, "deduplicate by identity")
error(api.CONFLICT, lambda:store.expose("alias", marker))
error(api.CONFLICT, lambda:store.expose("marker", Marker(), n.parent))
error(api.BAD_TYPE, lambda:n.set("label", 123))
error(api.INVALID, lambda:n.set("position", [1, 0, float("inf")]))
error(api.INVALID, lambda:n.set("label", "a"*256))
error(api.READ_ONLY, lambda:n.set("moves", 42))
error(api.UNKNOWN, lambda:n.call("move", (1, 1, 1)))
error(api.BAD_TYPE, lambda:store.access(n, api.CALL, "moveBy", [(2,3,4)], expected=api.BOOL))
check(marker.moves==0,"bad signature had effects")
rows=store.request("children",{"oid":n.parent.oid})
check(rows["total"]==1 and rows["items"][0]["oid"]==n.oid, "only nodes in tree")
check(store.request("search",{"query":"MARKER"})["total"]==1, "search")
store.request("set", {"oid":n.oid,"attr":"position","val":[3,4,5]})
r=store.request("invoke",{"oid":n.oid,"attr":"moveBy","args":[[1,2,3]]})
check(r["result"]==(4,6,8) and marker.moves==1, "one dispatch")
ref=weakref.ref(marker)
n.parent.remove()
del marker
gc.collect()
check(ref() is None and not n.alive,"object released after subtree removal")
error(api.STALE, lambda:n.get("position"))

class Broken:
    @property
    @api.public_field(api.INT, name="dup")
    def one(self):return 1
    @api.public_method(api.INT, name="dup")
    def another(self):return 1

error(api.CONFLICT, lambda:store.expose("broken", Broken()))
check(not store.children(),"failed registration rolled back")
p=store.add("pages","Root")
children=[store.add(str(i),"Thing",p) for i in range(202)]
check(store.request("children",{"oid":p.oid,"offset":200})["offset"]==200,"page end")
for child in children[20:]:
    child.remove()
check(store.request("children",{"oid":p.oid,"offset":200})["offset"]==0,"clamp page after shrink")
store.reset()
check(not p.alive,"root removal")
class Failures:
    @property
    def private(self):
        raise AssertionError("private getter touched")
    @property
    @api.public_field(api.TEXT)
    def bad(self):
        raise RuntimeError("ordinary failure")
    @property
    @api.public_field(api.INT)
    def good(self):
        return 4
    @api.public_method(api.VOID)
    def gone(self):
        raise RuntimeError("self == NULL")
bad=store.expose("errors",Failures())
attrs=store.request("inspect",{"oid":bad.oid})["attrs"]
check(len(attrs)==2 and attrs[1]["value"]==4 and "error" in attrs[0],"single getter failure")
error(api.STALE,lambda:bad.call("gone"))
check(not bad.alive,"expired reference invalidated")
with Host(sys.argv[1], logger=log.append) as host:
    objects=host.game()
    marker,node=attach(objects)
    count={"v":0}
    node.method("count",api.INT,[api.INT],lambda v:v)
    node.method("echo",api.TEXT,[api.TEXT],lambda s:s)
    node.method("flag",api.BOOL,[api.BOOL],lambda value:value)
    node.method("ratio",api.NUMBER,[api.NUMBER],lambda value:value)
    old=objects.expose("errors",Failures())
    disabled=["orchard.trade","orchard.cherry","orchard.live"]
    host.start(disabled=disabled)
    mover="test.nudge" if "test.nudge" in host.modules() else "demo.move"
    def run(line, expected):
        start=len(log)
        check(host.execute(line),line)
        output="\n".join(log[start:])
        check(expected in output,(line,expected,output))
    run("objects","scene / marker (Marker) #"+node.oid)
    run("children scene","scene / marker")
    run("search MARKER","scene / marker")
    run("inspect #"+node.oid,"moves = 0 [read only]")
    run("edit scene/marker position 5 2 1","position -> ok")
    run("edit scene/marker position 7 8 9 extra","invalid argument")
    run("edit marker position 10001 2 3","rejected by host")
    run(mover+" scene/marker","x=5.000000 -> 6.000000")
    run("inspect marker","position = 6,2,1")
    run("invoke marker moveBy 1 0 1","moveBy -> 7,2,2")
    check(marker.position==(7,2,2) and marker.moves==2,"shared instance")
    run('edit marker label "你好 世界"',"label -> ok")
    check(node.get("label")=="你好 世界","UTF-8 round trip")
    run("edit marker moves 12","read only")
    run("invoke marker echo \"two words\"","echo -> two words")
    run("invoke marker count 9223372036854775807","count -> 9223372036854775807")
    run("invoke marker flag false","flag -> false")
    run("invoke marker ratio 1.5","ratio -> 1.5")
    run("invoke marker count 2.2","type mismatch")
    run("invoke marker _hidden","unknown member")
    run("inspect errors","good = 4")
    run("invoke errors gone","stale object")
    check(not old.alive, "expired node retired across ABI")
    result=[]
    def other():
        try:
            node.set("label","not allowed")
        except api.ObjectError as e:
            result.append(e.code)
    thread=threading.Thread(target=other)
    thread.start()
    thread.join()
    check(result==[api.WRONG_THREAD],"wrong-thread call")
    left,right=objects.session(capacity=2),objects.session()
    def enqueue():
        left.nxe_submit(1,"set",json.dumps(dict(oid=node.oid,attr="label",val="from panel")))
        right.nxe_submit(1,"inspect",json.dumps(dict(oid=node.oid)))
    thread=threading.Thread(target=enqueue)
    thread.start()
    thread.join()
    error(api.CONFLICT,lambda:left.nxe_submit(1,"roots"))
    left.nxe_submit(2,"children","not JSON")
    error(api.REJECTED,lambda:left.nxe_submit(3,"roots"))
    check(left.nxe_poll()=="" and left.pump(1)==1,"explicit pump")
    run("inspect marker","label = from panel")
    right.pump()
    data=json.loads(right.nxe_poll())[0]["data"]
    check(data["oid"]==node.oid and data["label"]=="marker","per-panel reply")
    left.pump()
    replies=json.loads(left.nxe_poll())
    check(replies[0]["ok"] and replies[1]["code"]==api.INVALID,"bad request isolated")
    check(left.nxe_poll()=="" and right.nxe_poll()=="","poll exactly once")
    left.nxe_submit(1,"invoke",json.dumps(dict(oid=node.oid,attr="moveBy",args=[[1,1,1]])))
    check(left.pump()==1 and left.pump()==0 and marker.moves==3,"mutation is not replayed")
    left.nxe_poll()
    left.nxe_submit(1,"set",json.dumps(dict(oid=node.oid,attr="position",val=[10,10,10])))
    right.close()
    error(api.STALE,lambda:right.nxe_submit(3,"roots"))
    another=objects.add("other","Root")
    objects.expose("marker",Marker(),another)
    run("inspect marker","ambiguous object")
    objects.reset()
    replacement,new=attach(objects)
    check(new.id!=node.id,"never recycle after reset")
    left.pump()
    check(json.loads(left.nxe_poll())[0]["code"]==api.STALE,"pending edit rejected after reset")
    left.close()
    run("edit #"+node.oid+" position 3 2 1","stale object")
    check(replacement.position==(0,0,0),"old handle cannot update new instance")
    host.stop()
    host.start(disabled=disabled+["neoxexplorer"])
    check(not host.execute("objects"),"Explorer disabled")
    run(mover+" scene/marker","x=0.000000 -> 1.000000")
    check(replacement.position==(1,0,0),"native mod works without Explorer")
    host.stop()
error(api.STALE,lambda:new.get("position"))
print("shared checks passed")
