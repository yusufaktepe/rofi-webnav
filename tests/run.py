import tempfile,os,json,sqlite3,subprocess,pathlib
tmp=tempfile.TemporaryDirectory(); p=pathlib.Path(tmp.name); profile=p/'Default';profile.mkdir(); state=p/'state'; config=p/'config'; config.mkdir()
def b(id,nick=None):return dict(type='url',guid=id,name=id,url='https://'+id+'.test',meta_info={'Nickname':nick} if nick else {})
def f(id,children):return dict(type='folder',guid=id,name=id,children=children)
def write(file,children):file.write_text(json.dumps({'roots':{'bookmark_bar':{'children':children},'other':{'children':[b('excluded','ex')]},'synced':{'children':[b('mobile','mob')]}}}))
write(profile/'Bookmarks',[b('a','aa'),f('f',[b('b')])]);
c=sqlite3.connect(profile/'History');c.executescript('CREATE TABLE urls(id INTEGER PRIMARY KEY,title TEXT,url TEXT,hidden INTEGER,last_visit_time INTEGER); INSERT INTO urls VALUES(1,"old","https://old.test",0,1),(2,"new","https://new.test",0,2),(3,"hidden","https://hidden.test",1,3);');c.close()
base={**{k:v for k,v in os.environ.items() if not k.startswith("ROFI_WEBNAV_")},'ROFI_WEBNAV_PROFILE':str(profile),'XDG_STATE_HOME':str(state),'XDG_CONFIG_HOME':str(config)}
def run(browser,mode=None,env=None):subprocess.run([str(pathlib.Path(__file__).resolve().parent/'test'),mode or browser],env={**base,'ROFI_WEBNAV_BROWSER':browser,**(env or {})},check=True)
run('vivaldi'); write(profile/'AccountBookmarks',[b('a')]);
for browser in ['chromium','chrome','brave','edge','opera']:run(browser)
assert len(list((state/'rofi-webnav').iterdir()))==6
# Keep the readable source even when its sibling is corrupt.
for good, bad, label in [('Bookmarks','AccountBookmarks','partial-local'),('AccountBookmarks','Bookmarks','partial-account')]:
 partial=p/label;partial.mkdir();write(partial/good,[b('a')]);(partial/bad).write_text('invalid JSON')
 run('chromium',label,{'ROFI_WEBNAV_PROFILE':str(partial),'XDG_STATE_HOME':str(p/(label+'-state'))})
ff=config/'mozilla'/'firefox';ff.mkdir(parents=True);fprof=ff/'abc.default-release';fprof.mkdir();(ff/'profiles.ini').write_text('[Profile0]\nName=default-release\nIsRelative=1\nPath=abc.default-release\nDefault=1\n[Install123]\nDefault=abc.default-release\nLocked=1\n');
c=sqlite3.connect(fprof/'places.sqlite'); c.executescript('''CREATE TABLE moz_places(id INTEGER PRIMARY KEY,title TEXT,url TEXT,hidden INTEGER,last_visit_date INTEGER); CREATE TABLE moz_bookmarks(id INTEGER PRIMARY KEY,type INTEGER,fk INTEGER,parent INTEGER,position INTEGER,title TEXT,guid TEXT); CREATE TABLE moz_keywords(id INTEGER PRIMARY KEY,keyword TEXT,place_id INTEGER,post_data TEXT); INSERT INTO moz_places VALUES(1,'A','https://a.test',0,NULL),(2,'B','https://b.test',0,NULL),(3,'C','https://c.test',0,NULL),(4,'Template','https://search.test/?q=%s',0,NULL),(5,'Excluded','https://excluded.test',0,NULL),(6,'Old','https://old.test',0,1),(7,'New','https://new.test',0,2),(8,'Hidden','https://hidden.test',1,3),(9,'Smart','place:sort=8',0,NULL),(10,'Mobile','https://mobile.test',0,NULL); INSERT INTO moz_bookmarks VALUES (1,2,NULL,0,0,'','root________'),(2,2,NULL,1,0,'Toolbar','toolbar_____'),(3,2,NULL,1,1,'Menu','menu________'),(4,2,NULL,1,2,'Other','unfiled_____'),(5,2,NULL,1,3,'Mobile','mobile______'),(6,2,NULL,2,0,'Folder','f'),(7,1,1,2,0,'A','a'),(8,1,2,6,0,'B','b'),(9,1,4,6,1,'Template','template'),(10,1,3,3,0,'C','c'),(11,1,5,4,0,'Excluded','excluded'),(12,1,9,6,2,'Smart','smart'),(13,1,10,5,0,'Mobile','mobile'),(14,3,NULL,2,2,NULL,'separator'); UPDATE moz_bookmarks SET position=1 WHERE guid='f'; INSERT INTO moz_keywords VALUES(1,'aa',1,NULL),(2,'cc',3,''),(3,'search',4,NULL),(4,'post',2,'q=%s');''');c.commit();c.close()
# Firefox folder-first ordering differs from flat traversal; toolbar root -> folder (first), then A.
run('firefox',env={'ROFI_WEBNAV_PROFILE':''}); run('invalid','bad')
# Exercise lock fallback both backends on clean profile state with same fixture.
for browser,path,prof in [('vivaldi',profile/'History',profile),('firefox',fprof/'places.sqlite',fprof)]:
 if browser=='vivaldi': (profile/'AccountBookmarks').unlink()
 for journal in ['delete','wal']:
  lock=sqlite3.connect(path);lock.execute('PRAGMA journal_mode='+journal);lock.execute('PRAGMA locking_mode=EXCLUSIVE');lock.execute('BEGIN EXCLUSIVE'); lock.commit()
  try:
   with sqlite3.connect(path,timeout=.01) as other: other.execute('SELECT * FROM '+('urls' if browser=='vivaldi' else 'moz_places')).fetchall()
  except sqlite3.OperationalError as e: print('Confirmed',browser,journal,e,flush=True)
  else: print('Lock not retained',browser,journal,flush=True)
  # use isolated state to exercise navigation on fresh state
  run(browser,env={'ROFI_WEBNAV_PROFILE':str(prof),'XDG_STATE_HOME':str(p/f'{browser}-{journal}')});lock.close()
print('PASS',p)

# Additional regression suites, with isolated state paths.
bins=pathlib.Path(__file__).resolve().parent
for browser,prof in [('vivaldi',profile),('firefox',fprof)]:
 for limit,count in [('0',2),('1',1),('invalid',2)]:
  for remember in ['0','1']:
   env={**base,'ROFI_WEBNAV_BROWSER':browser,'ROFI_WEBNAV_PROFILE':str(prof),'ROFI_WEBNAV_HISTORY_LIMIT':limit,'ROFI_WEBNAV_REMEMBER_ROW':remember,'XDG_STATE_HOME':str(p/f'opt-{browser}-{limit}-{remember}')}
   subprocess.run([str(bins/'opt-test'),browser,str(count)],env=env,check=True)
 for remember in ['0','1']:
  dest=p/f'args-{browser}-{remember}'
  launch=p/'launch';launch.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > "$TEST_ARGS"\n');launch.chmod(0o700)
  env={**base,'ROFI_WEBNAV_BROWSER':browser,'ROFI_WEBNAV_PROFILE':str(prof),'ROFI_WEBNAV_EXEC':str(launch),'ROFI_WEBNAV_REMEMBER_ROW':remember,'TEST_ARGS':str(dest),'XDG_STATE_HOME':str(p/f'launch-{browser}-{remember}')}
  subprocess.run([str(bins/'launchtest'),'off' if remember=='0' else 'on'],env=env,check=True)
  args=dest.read_text().splitlines()
  assert args==(['--profile',str(prof),'--new-tab','https://example.test/'] if browser=='firefox' else ['--user-data-dir='+str(prof.parent),'--profile-directory='+prof.name,'https://example.test/'])
statepath=p/'concurrent'/'state'
subprocess.run([str(bins/'state-test'),str(statepath)],check=True)
assert list(statepath.parent.iterdir())==[statepath]
# Search fixture: no live network. The C test injects suggestion responses.
launch=p/'search-launch';launch.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > "$TEST_ARGS"\n');launch.chmod(0o700)
env={**base,'ROFI_WEBNAV_BROWSER':'vivaldi','ROFI_WEBNAV_EXEC':str(launch),'TEST_ARGS':str(p/'search-args'),'XDG_STATE_HOME':str(p/'search-state')}
for limit, language, count, encoded in [
    ('', '', 10, ''), ('3', 'tr', 3, 'tr'), ('0', 'en', 0, 'en'),
    ('1', 'en-US', 1, 'en-US'), ('100', 'zh-CN', 100, 'zh-CN'),
    ('101', '', 10, ''), ('-1', '', 10, ''), ('3x', '', 10, ''),
    ('999999999999999999999999999999999', '', 10, ''), ('2', 'en&x=1', 2, 'en%26x%3D1')]:
 subprocess.run([str(bins/'search-test'),str(count),encoded],env={**env,'ROFI_WEBNAV_SUGGESTION_LIMIT':limit,'ROFI_WEBNAV_SUGGESTION_LANGUAGE':language},check=True)
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Thread
class Suggestions(BaseHTTPRequestHandler):
 def do_GET(self):
  code=503 if self.path=='/failure' else 200
  body=b'not JSON' if self.path=='/invalid' else b'["loopback",["loopback suggestion"]]'
  self.send_response(code); self.send_header('Content-Length',str(len(body))); self.end_headers(); self.wfile.write(body)
 def log_message(self,*args): pass
with ThreadingHTTPServer(('127.0.0.1',0),Suggestions) as server:
 thread=Thread(target=server.serve_forever,daemon=True); thread.start()
 try:
  subprocess.run([str(bins/'search-test')],env={**env,'TEST_SUGGEST_URL':f'http://127.0.0.1:{server.server_port}/'},check=True)
 finally:
  server.shutdown(); thread.join()
print('All regression tests passed')
