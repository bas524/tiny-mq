"""Trusted local AEF coordinator; model output has no control-plane authority."""
import contextlib
import datetime
import fcntl
import hashlib
import json
import os
import re
import shlex
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path
from workflow_contract import _no_links, _safe_path, load_contract, digest, validate_links, rebase_archive_links
from workflow_model_identity import bind_models, execution_identity, unique_object, validate_role_claim
from workflow_policy import resolve_codex_source, valid_source, evaluate_gate

ROLES = ('critic','producer','reviewer','conformance','nfr','security','docwriter','explainer')

# Captured during trusted module load, never reread from candidate files.
_OBSERVER_SOURCE = r'''"""Trusted standalone waiter. Imports only Python standard library, never candidate code."""
import contextlib
import datetime
import hashlib
import json
import os
import re
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
from pathlib import Path


def digest(value):
    return hashlib.sha256(json.dumps(value,sort_keys=True,ensure_ascii=False).encode()).hexdigest()


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def now():
    return datetime.datetime.now(datetime.timezone.utc).isoformat()


def claude_result(events, model):
    """Validate Claude Code's raw stream before using its terminal result."""
    starts=[event for event in events if event.get('type')=='system' and event.get('subtype')=='init']
    results=[event for event in events if event.get('type')=='result']
    messages=[event for event in events if event.get('type')=='assistant']
    if len(starts)!=1 or len(results)!=1 or not messages or events[-1]!=results[0]:
        raise ValueError('missing unique Claude Code initialization or completion')
    start, result=starts[0], results[0]
    session=start.get('session_id')
    model_usage=result.get('modelUsage',{})
    if (not isinstance(session,str) or not re.fullmatch(r'[0-9a-f-]{36}',session)
            or start.get('model')!=model or start.get('tools')!=[] or start.get('mcp_servers')!=[]
            or result.get('session_id')!=session or result.get('is_error') is not False
            or result.get('subtype')!='success' or result.get('stop_reason')!='end_turn'
            or not isinstance(model_usage,dict) or set(model_usage)-{model}):
        raise ValueError('Claude Code model, tools or completion mismatch')
    if any(event.get('type') not in ('system','assistant','result','rate_limit_event') for event in events):
        raise ValueError('unexpected Claude Code interaction in tool-free session')
    for event in messages:
        message=event.get('message',{})
        if (event.get('session_id')!=session or message.get('model')!=model
                or any(block.get('type') not in ('text','thinking','redacted_thinking')
                       for block in message.get('content',[]))):
            raise ValueError('unexpected Claude Code tool use or model')
    if any(result.get('usage',{}).get('server_tool_use',{}).values()):
        raise ValueError('unexpected Claude Code server tool use')
    if not isinstance(result.get('result'),str) or not result['result'].strip():
        raise ValueError('empty Claude Code result')
    return result


def claude_model_conflict(path, model, aliases):
    """Claude Code's typed metadata can disprove the pin, but does not prove coverage."""
    expected=aliases[model]['id']
    with Path(path).open() as stream:
        for line in stream:
            try:
                event=json.loads(line)
            except ValueError:
                # An interrupted client may leave an incomplete last record.
                continue
            if not isinstance(event,dict):continue
            labels=[]
            if event.get('type')=='system' and event.get('subtype')=='init':
                labels.append(event.get('model'))
            elif event.get('type')=='assistant' and isinstance(event.get('message'),dict):
                labels.append(event['message'].get('model'))
            elif event.get('type')=='result' and isinstance(event.get('modelUsage'),dict):
                labels.extend(event['modelUsage'])
            if any(isinstance(label,str) and label and aliases.get(label,{}).get('id')!=expected
                   for label in labels):
                return True
    return False


def private_file(path, text, mode=0o600):
    fd=os.open(path,os.O_WRONLY|os.O_CREAT|os.O_EXCL,mode)
    with os.fdopen(fd,'w') as stream:
        stream.write(text);stream.flush();os.fsync(stream.fileno())


VK_MODEL = 'claude-opus-5-5'
VK_BASE_URL = 'https://ai-proxy.vk.team'
VK_RESPONSES = 'vk-responses'
VK_FLASH_ALIAS = 'claude-deepseek-flash'
VK_FLASH_API_MODEL = 'deepseek-flash'
VK_TOKEN_KEY = 'VK_AI_TOKEN'
VK_TOKEN_LIMIT = 4096


def provider_binding(model):
    if model == VK_MODEL:
        return 'vk', 'claude-code', VK_BASE_URL
    if model == VK_FLASH_ALIAS:
        return VK_RESPONSES, VK_RESPONSES, VK_BASE_URL+'/v1'
    if isinstance(model, str) and model.startswith('deepseek-'):
        return 'deepseek', 'deepseek' if model == 'deepseek-flash' else 'deepseek-pro', 'https://api.deepseek.com/'
    if isinstance(model, str) and model.startswith('gpt-'):
        return 'openai', None, 'https://api.openai.com/v1/'
    raise ValueError('unapproved model provider')


def validate_provider_role(provider, actor):
    if provider=='vk' and actor!='critic':
        raise ValueError('corporate Claude Code route is limited to the critic')
    if provider==VK_RESPONSES and actor not in ('conformance','docwriter'):
        raise ValueError('corporate Flash Responses route is limited to conformance and docwriter')


def api_model(model):
    return VK_FLASH_API_MODEL if model==VK_FLASH_ALIAS else model


def uses_corporate_token(provider):
    return provider in ('vk', VK_RESPONSES)


def claude_arguments(model):
    return ['--bare','--print','--verbose','--output-format','stream-json','--tools','',
            '--no-session-persistence','--setting-sources','','--strict-mcp-config',
            '--mcp-config','{"mcpServers":{}}','--permission-mode','dontAsk','--model',model]


def claude_metadata():
    return {'provider':'vk','profile':'claude-code','wire_api':'messages',
            'base_url':VK_BASE_URL,'api_model':VK_MODEL,'client':'claude-code','tool_mode':'disabled'}


def valid_corporate_token(token):
    return isinstance(token, bytes) and 0 < len(token) <= VK_TOKEN_LIMIT and all(33 <= b <= 126 for b in token)


def load_provider_layer(profile, config_home=None):
    if sys.version_info<(3,11):
        raise ValueError('provider/auth transport requires Python >=3.11 with stdlib tomllib')
    import tomllib
    if profile==VK_RESPONSES:
        return {'provider':{'name':'Corporate VK Responses','base_url':VK_BASE_URL+'/v1',
                            'wire_api':'responses','supports_websockets':False,
                            'http_headers':{'Plugin-Type':'codex'}},
                'auth':{'command':str(Path('/bin/cat').resolve()),'args':[]}}
    if profile not in ('deepseek','deepseek-pro'):
        raise ValueError('unapproved provider profile')
    home=Path(config_home) if config_home is not None else Path(os.environ.get('CODEX_HOME',str(Path.home()/'.codex')))
    provider={};auth={}
    try:
        paths=[home/'config.toml',home/(profile+'.config.toml')]
        if not paths[1].is_file():raise ValueError()
        for path in paths:
            if not path.is_file():continue
            with path.open('rb') as stream:document=tomllib.load(stream)
            current=document.get('model_providers',{}).get('deepseek',{})
            if not isinstance(current,dict):raise ValueError()
            current=dict(current);inline=current.pop('auth',{})
            if not isinstance(inline,dict):raise ValueError()
            provider.update(current);auth.update(inline)
        if (set(provider)-{'name','base_url','wire_api','supports_websockets'}
                or not isinstance(provider.get('name','Direct DeepSeek'),str)
                or not isinstance(provider.get('base_url'),str)
                or provider['base_url'].rstrip('/')!='https://api.deepseek.com'
                or provider.get('wire_api')!='responses'
                or ('supports_websockets' in provider and provider['supports_websockets'] is not False)
                or set(auth)!={'command','args'} or not isinstance(auth['command'],str)
                or not auth['command'] or not isinstance(auth['args'],list)
                or not all(isinstance(value,str) for value in auth['args'])):
            raise ValueError()
        executable=auth['command'] if Path(auth['command']).is_absolute() else shutil.which(auth['command'])
        if not executable or not Path(executable).is_file():raise ValueError()
        auth['command']=str(Path(executable).resolve())
    except (OSError,ValueError,TypeError,KeyError,AttributeError):
        # TOML exceptions may contain source text; never leak auth args/keys.
        raise ValueError('trusted direct provider/auth configuration unavailable or unsupported') from None
    return {'provider':provider,'auth':auth}


@contextlib.contextmanager
def provider_launch(control, policy, command, env, credential=None):
    if policy['provider']=='openai':
        yield command,env,{'provider':'openai','profile':None}
        return
    provider=policy['provider']
    if uses_corporate_token(provider) and not valid_corporate_token(credential):
        raise ValueError('corporate provider credential unavailable or invalid')
    parent=Path(control)/'private'
    if parent.is_symlink():raise ValueError('private provider control path is a symlink')
    parent.mkdir(mode=0o700,exist_ok=True);os.chmod(parent,0o700)
    if provider=='vk':
        with tempfile.TemporaryDirectory(prefix='claude-',dir=parent) as temporary:
            # Model-side commands and MCP are disabled. Run from the private directory
            # to prevent loading project instructions and workspace configuration.
            client_env={key:env[key] for key in ('PATH','HOME','LANG','LC_ALL','USER','LOGNAME') if key in env}
            client_env.update(
                CLAUDE_CONFIG_DIR=temporary, TMPDIR=temporary, HOME=temporary,
                ANTHROPIC_BASE_URL=VK_BASE_URL, ANTHROPIC_AUTH_TOKEN=credential.decode('ascii'),
                ANTHROPIC_CUSTOM_HEADERS='Plugin-Type: claude-code', ANTHROPIC_MODEL=VK_MODEL,
                ANTHROPIC_SMALL_FAST_MODEL=VK_MODEL, ANTHROPIC_DEFAULT_SONNET_MODEL=VK_MODEL,
                ANTHROPIC_DEFAULT_OPUS_MODEL=VK_MODEL, ANTHROPIC_DEFAULT_HAIKU_MODEL=VK_MODEL,
                CLAUDE_CODE_SUBAGENT_MODEL=VK_MODEL, CLAUDE_CODE_CONTEXT_LIMIT='1000000',
                API_TIMEOUT_MS='600000', AI_LOG_ENDPOINT='', DISABLE_TELEMETRY='1',
                DISABLE_AUTOUPDATER='1', CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC='1',
                CLAUDE_CODE_DISABLE_ADAPTIVE_THINKING='1',
            )
            yield command,client_env,claude_metadata()
        return
    layer=load_provider_layer(policy['profile'])
    with tempfile.TemporaryDirectory(prefix='provider-',dir=parent) as temporary:
        private=Path(temporary);os.chmod(private,0o700)
        spec=private/'auth.json';bridge=private/'auth-bridge.py'
        auth=layer['auth']
        if provider==VK_RESPONSES:
            token=private/'token'
            private_file(token,credential.decode('ascii'))
            auth={**auth,'args':[str(token)]}
        private_file(spec,json.dumps({**auth,'codex_home':os.environ.get('CODEX_HOME',str(Path.home()/'.codex'))}))
        private_file(bridge,
            'import json,os,sys\nfrom pathlib import Path\n'
            'try:\n'
            ' d=json.loads(Path(__file__).with_name("auth.json").read_text())\n'
            ' os.environ["CODEX_HOME"]=d["codex_home"]\n'
            ' fd=os.open(os.devnull,os.O_WRONLY);os.dup2(fd,2);os.close(fd)\n'
            ' os.execv(d["command"],[d["command"],*d["args"]])\n'
            'except Exception:\n'
            ' sys.stderr.write("provider authentication helper failed\\n");sys.exit(1)\n',0o700)
        effective={**layer['provider'],'auth':{'command':sys.executable,'args':['-I','-S','-B',str(bridge)]}}
        # Only known scalar provider fields and the private bridge are emitted.
        fields=[]
        for key in ('name','base_url','wire_api','supports_websockets'):
            if key in effective:fields.append(key+'='+json.dumps(effective[key]))
        if provider==VK_RESPONSES:
            header=effective['http_headers']['Plugin-Type']
            fields.append('http_headers={"Plugin-Type"='+json.dumps(header)+'}')
        fields.append('auth={command='+json.dumps(sys.executable)+',args=["-I","-S","-B",'+json.dumps(str(bridge))+']}')
        setting='model_providers.'+provider+'={'+','.join(fields)+'}'
        launch=list(command[:-1])+['-c',setting,'-']
        private_file(private/(policy['profile']+'.config.toml'),'# Minimal trusted provider profile.\n')
        metadata={'provider':provider,'profile':policy['profile'],'wire_api':layer['provider']['wire_api'],
                  'base_url':layer['provider']['base_url'],'provider_layer_hash':digest(layer),
                  'auth_executable_sha256':sha(layer['auth']['command'])}
        if 'supports_websockets' in layer['provider']:
            metadata['supports_websockets']=layer['provider']['supports_websockets']
        client_env=dict(env,CODEX_HOME=str(private))
        client_env.pop(VK_TOKEN_KEY,None)
        if provider==VK_RESPONSES:
            metadata.update(api_model=api_model(policy['model']),client='codex',tool_mode='sandboxed')
        yield launch,client_env,metadata


def subject(root, git_binary, git_sha256):
    if sha(git_binary)!=git_sha256:raise ValueError('trusted Git binary changed')
    def git(*args):
        result=subprocess.run([git_binary,'-c','core.hooksPath=/dev/null',*args],cwd=root,
            env={**os.environ,'GIT_OPTIONAL_LOCKS':'0','GIT_CONFIG_GLOBAL':'/dev/null','GIT_CONFIG_NOSYSTEM':'1'},
            capture_output=True,text=True,timeout=30)
        if result.returncode:raise ValueError('subject Git query failed')
        return result.stdout
    names=git('ls-files','-co','--exclude-standard','-z').split('\0')
    data={}
    for name in sorted(set(names)-{''}):
        if name.startswith('handoffs/') or name.endswith('/acceptance.md'):continue
        path=Path(root)/name
        data[name]=[path.lstat().st_mode,os.readlink(path) if path.is_symlink() else sha(path)] if path.exists() or path.is_symlink() else None
    return digest({'base':git('rev-parse','HEAD').strip(),'files':data})


def regular_control_file(path):
    path=Path(path)
    if path.is_symlink() or not stat.S_ISREG(path.stat().st_mode):raise ValueError('invalid control file')
    if path.stat().st_uid!=os.getuid() or stat.S_IMODE(path.stat().st_mode)&0o022:
        raise ValueError('unsafe control file permissions')
    return path


def validate_plan(plan_path, snapshot_path=None):
    plan_path=regular_control_file(plan_path).resolve()
    if plan_path.parent.name!='observations':raise ValueError('invalid observer plan directory')
    control=plan_path.parent.parent
    state=json.loads(regular_control_file(control/'state.json').read_text())
    frozen=state['observer_snapshot']
    snapshot=regular_control_file(snapshot_path or frozen['path']).resolve()
    if (snapshot!=Path(frozen['path']) or snapshot.parent!=control
            or sha(snapshot)!=frozen['sha256'] or stat.S_IMODE(snapshot.stat().st_mode)&0o222
            or sha(Path(sys.executable).resolve())!=frozen['python_sha256']):
        raise ValueError('trusted observer snapshot/interpreter changed')
    plan=json.loads(plan_path.read_text())
    execution=plan['execution']
    if not isinstance(execution,str) or not re.fullmatch('[A-Za-z0-9_-]{1,128}',execution):
        raise ValueError('invalid observer execution id')
    checkpoint=state['checkpoint']
    if (plan_path.name!=execution+'-plan.json' or Path(plan['outcome'])!=control/'observations'/(execution+'.json')
            or plan['cwd']!=frozen['root'] or plan['control']!=str(control)
            or plan['snapshot_sha256']!=frozen['sha256']
            or plan['subject']!=checkpoint['subject'] or checkpoint['execution']!=execution
            or plan['actor']!=checkpoint['actor']
            or plan.get('request_hash')!=checkpoint['request_hash']
            or plan['request_hash']!=digest({key:value for key,value in plan.items() if key!='request_hash'})):
        raise ValueError('observer plan/checkpoint binding mismatch')
    actor=plan['actor'];model=state['models'][actor]
    provider,profile,_=provider_binding(model)
    validate_provider_role(provider,actor)
    policy={'provider':provider,'profile':profile,'model':model}
    if plan['provider']!=provider or plan['policy']!=policy:
        raise ValueError('observer role/provider binding mismatch')
    paths=[];output=Path(state['output'])
    for key in ('raw_log','last','stderr'):
        path=Path(plan[key])
        if path.parent not in (output,output/'observer') or path.is_symlink():
            raise ValueError('observer output outside protected log scope')
        if any(parent.is_symlink() for parent in (path.parent,output)):
            raise ValueError('observer output symlink')
        paths.append(str(path))
    if len(set(paths))!=3:raise ValueError('observer outputs overlap')
    command=plan['argv']
    if not isinstance(command,list) or not command or not all(isinstance(x,str) for x in command):
        raise ValueError('invalid observer client argv')
    if provider=='vk':
        if command[1:]!=claude_arguments(model):
            raise ValueError('observer corporate critic command mismatch')
    if provider==VK_RESPONSES:
        expected=['exec','--ignore-user-config','--ignore-rules','--json','--model',api_model(model)]
        if command[1:7]!=expected or command.count('--model')!=1:
            raise ValueError('observer corporate Flash command mismatch')
    if not Path(command[0]).is_absolute() or sha(Path(command[0]).resolve())!=plan['binary_sha256']:
        raise ValueError('native binary changed before dispatch')
    timeout=plan.get('timeout',600)
    if not isinstance(timeout,(int,float)) or isinstance(timeout,bool) or not 0<timeout<=1800:
        raise ValueError('invalid bounded observer timeout')
    return plan,control,frozen,policy,state['model_aliases']


def observe(plan_path, snapshot_path=None):
    plan,control,frozen,policy,aliases=validate_plan(plan_path,snapshot_path)
    record={key:value for key,value in plan.items() if key!='prompt'}
    record.update(exit_code=None,completed_at=None)
    try:
        credential=sys.stdin.buffer.read(VK_TOKEN_LIMIT+1) if uses_corporate_token(policy['provider']) else None
        with provider_launch(control,policy,plan['argv'],dict(os.environ),credential) as (argv,env,metadata):
            record.update(argv=argv,provider_metadata=metadata)
            with Path(plan['raw_log']).open('x') as stdout,Path(plan['stderr']).open('x') as stderr:
                cwd=env['CLAUDE_CONFIG_DIR'] if policy['provider']=='vk' else plan['cwd']
                child=subprocess.Popen(argv,cwd=cwd,env=env,stdin=subprocess.PIPE,
                    stdout=stdout,stderr=stderr,text=True,start_new_session=True)
                try:
                    child.communicate(plan['prompt'],timeout=plan['timeout'])
                except subprocess.TimeoutExpired:
                    os.killpg(child.pid,signal.SIGKILL)
                    child.communicate(timeout=5)
                    record['infrastructure_error']='TimeoutExpired'
                record['exit_code']=child.returncode
    except Exception as error:
        record['infrastructure_error']=type(error).__name__
    try:
        if (policy['provider']=='vk' and Path(plan['raw_log']).is_file()
                and claude_model_conflict(plan['raw_log'],policy['model'],aliases)):
            record['model_observation']={'status':'conflict'}
        record['after_subject']=subject(plan['cwd'],frozen['git_binary'],frozen['git_sha256'])
    except Exception as error:
        record['infrastructure_error']=type(error).__name__
    record.update(completed_at=now(),
        log_sha256=sha(plan['raw_log']) if Path(plan['raw_log']).is_file() else None,
        last_sha256=sha(plan['last']) if Path(plan['last']).is_file() else None)
    temporary=Path(plan['outcome']+'.tmp')
    private_file(temporary,json.dumps(record))
    os.replace(temporary,plan['outcome'])


if __name__=='__main__':
    if len(sys.argv)!=2:raise SystemExit('trusted observer requires one protected plan')
    observe(sys.argv[1],Path(__file__))
'''
_RUNTIME_SHA256 = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
_OBSERVER_SHA256 = hashlib.sha256(_OBSERVER_SOURCE.encode()).hexdigest()
_FROZEN_HOST = {'__name__':'_aef_trusted_observer'}
exec(compile(_OBSERVER_SOURCE, '<trusted-aef-observer>', 'exec'), _FROZEN_HOST)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def now():
    return datetime.datetime.now(datetime.timezone.utc).isoformat()


class Runtime:
    def __init__(self, root, executor=None, source_reader=None, check_runner=None, *, change=None, profile=None):
        self.root = Path(root).resolve()
        self.injected = any(x is not None for x in (executor, source_reader, check_runner))
        self.executor = executor or self._execute
        self.source_reader = source_reader or resolve_codex_source
        self.check_runner = check_runner
        self.config = {}
        self.config_path = self.root / '.claude/chain/chain.env'
        config_bytes = self.config_path.read_bytes()
        self.config_hash = hashlib.sha256(config_bytes).hexdigest()
        for line in config_bytes.decode('utf-8').splitlines():
            if re.match(r'^[A-Z_]+=',line):
                key, value = line.split('=',1)
                parts = shlex.split(value, comments=True)
                if len(parts) != 1:
                    raise ValueError('non-scalar chain configuration: ' + key)
                self.config[key] = parts[0]
        common = Path(self.git('rev-parse','--git-common-dir').strip())
        self.common = (self.root / common).resolve() if not common.is_absolute() else common.resolve()
        self.control = self.common / 'aef' / hashlib.sha256(str(self.root).encode()).hexdigest()[:24]
        self.registry_path = self.root / '.claude/chain/workflow-checks.json'
        self.registry = json.loads(self.registry_path.read_text(), object_pairs_hook=unique_object)
        if self.registry.get('version') != 1:
            raise ValueError('unsupported check registry')
        if profile is None and change is not None:
            checkpoint = self._dir(change) / 'state.json'
            if checkpoint.is_file():
                profile = json.loads(checkpoint.read_text()).get('profile', 'harness')
        self.profile_name = self.registry.get('default_profile') if profile is None else profile
        self.unavailable_profiles=self.registry.get('unavailable_profiles',{'cpp':'unavailable: product verification is not installed'})
        if self.profile_name in self.unavailable_profiles or self.profile_name not in self.registry.get('profiles',{}):
            raise ValueError('unknown or unavailable check profile')
        self.profile = self.registry['profiles'][self.profile_name]
        optional = self.profile.get('optional_code_paths', [])
        if (not isinstance(optional, list) or any(not isinstance(name, str) or not name
                or Path(name).is_absolute() or '..' in Path(name).parts
                or name not in self.profile.get('code_paths', []) for name in optional)):
            raise ValueError('invalid optional profile scope')
        for name in optional:
            base = self.root / name
            if base.is_symlink() or (base.exists() and not base.is_dir()):
                raise ValueError('optional profile scope must be a directory')

    def git(self, *args):
        result = subprocess.run(['git','-c','core.hooksPath=/dev/null',*args],cwd=self.root,capture_output=True,text=True,
                                env={**os.environ,'GIT_OPTIONAL_LOCKS':'0','GIT_CONFIG_GLOBAL':'/dev/null','GIT_CONFIG_NOSYSTEM':'1'})
        if result.returncode:
            raise ValueError(result.stderr.strip())
        return result.stdout

    def _name(self, change):
        if not re.fullmatch(r'[0-9]+-[a-z0-9-]+',change):
            raise ValueError('invalid change id')
        return change

    def _dir(self, change):
        return self.control / self._name(change)

    def _audit_directory(self, change):
        # Same worktree namespace as control; bundles remain outside the worktree.
        return self.common / 'aef-audit' / self.control.name / self._name(change)

    def _proposal(self, change):
        return self.root / 'openspec/changes' / self._name(change) / 'proposal.md'

    def _read(self, change):
        state = json.loads((self._dir(change) / 'state.json').read_text())
        if state.get('profile', 'harness') != self.profile_name:
            raise ValueError('check profile differs from pinned checkpoint')
        return state

    def _save(self, change, state):
        directory = self._dir(change)
        # This directory is never writable by a stage. Atomic publication under OS lock.
        tmp = directory / ('state-' + uuid.uuid4().hex)
        with tmp.open('x') as stream:
            json.dump(state,stream,ensure_ascii=False,sort_keys=True); stream.flush(); os.fsync(stream.fileno())
        os.replace(tmp,directory/'state.json')

    @contextlib.contextmanager
    def _lock(self, change, blocking=True):
        directory = self._dir(change); directory.mkdir(parents=True,exist_ok=True,mode=0o700)
        fd = os.open(directory/'lock',os.O_CREAT|os.O_RDWR,0o600)
        locked = False
        try:
            try:
                fcntl.flock(fd,fcntl.LOCK_EX | (0 if blocking else fcntl.LOCK_NB)); locked=True
            except BlockingIOError:
                pass
            yield locked
        finally:
            if locked:
                fcntl.flock(fd,fcntl.LOCK_UN)
            os.close(fd)

    def _pending(self, state, kind):
        card = {'kind':kind,'contract_hash':state['contract_hash'], 'action':{'business':'critic','architecture':'implement','acceptance':'accept','archive':'archive'}.get(kind,kind),
                'requirement_ids':state['requirement_ids'], 'acceptance_hash':state.get('acceptance_hash'), 'code_subject':self._subject(), 'nonce':uuid.uuid4().hex}
        if kind in ('acceptance','archive'):
            card['material_hash']=load_contract(self._proposal(state['change']))['material_hash']
        return {'kind':kind,'subject':digest(card),'card':card,
                'question':json.dumps(card,sort_keys=True,ensure_ascii=False)}

    def _event(self, state, kind, event, **data):
        state['events'].append({'time':now(),'kind':kind,'event':event,**data})

    def _model_preflight(self, state=None):
        if sha(self.config_path)!=self.config_hash:
            raise ValueError('chain.env changed after Runtime load; recheck model_identity')
        models = {role:self.config.get('MODEL_'+role.upper()) for role in ROLES}
        policy = self.registry.get('model_identity')
        active = [role for role in ROLES
                  if role not in ('nfr', 'conformance', 'security') or role in self.profile['gates']]
        bindings = bind_models(policy, models, active)
        for role, binding in bindings.items():
            provider = _FROZEN_HOST['provider_binding'](binding['model'])[0]
            _FROZEN_HOST['validate_provider_role'](provider,role)
        identity_hash = digest({'policy':policy, 'bindings':bindings, 'chain_env_sha256':self.config_hash})
        if state is not None:
            if (state.get('model_identity_hash')!=identity_hash or state.get('model_bindings')!=bindings
                    or state.get('model_aliases')!=policy['bindings']):
                raise ValueError('model_identity installation is not pinned; prepare a fresh checkpoint')
        return bindings, identity_hash

    def model_check(self):
        bindings, identity_hash = self._model_preflight()
        return {'profile':self.profile_name, 'bindings':bindings, 'model_identity_hash':identity_hash}

    def _model_outcome(self, state):
        """Read the protected observer outcome, never a role's submitted claim."""
        change = state['change']
        checkpoint = state.get('checkpoint') or {}
        execution, request_hash = checkpoint.get('execution'), checkpoint.get('request_hash')
        if not execution or not re.fullmatch(r'[A-Za-z0-9_-]{1,128}', execution) or not request_hash:
            raise ValueError('missing pinned model request')
        frozen = self._observer_snapshot(change, state)
        control = self._dir(change)
        path = control/'observations'/(execution+'.json')
        if not path.exists():
            raise InterruptedError('model request has no trusted exit observation')
        read_control = _FROZEN_HOST['regular_control_file']
        observed = json.loads(read_control(_no_links(path)).read_text())
        plan = json.loads(read_control(_no_links(path.with_name(execution+'-plan.json'))).read_text())
        expected = {'request_hash':request_hash, 'execution':execution, 'subject':checkpoint['subject'],
                    'actor':checkpoint['actor'], 'snapshot_sha256':frozen['sha256'], 'change':change,
                    'control':str(control), 'cwd':str(self.root), 'outcome':str(path)}
        policy = self.policy(change, checkpoint['actor'])
        expected_policy = {key:policy[key] for key in ('provider','profile','model')}
        if (request_hash != digest({key:value for key,value in plan.items() if key!='request_hash'})
                or any(plan.get(key)!=value or observed.get(key)!=value for key,value in expected.items())
                or plan['policy']!=expected_policy or plan['provider']!=policy['provider']
                or any(observed.get(key)!=plan.get(key) for key in
                       ('raw_log', 'last', 'stderr', 'provider', 'policy', 'binary_sha256'))
                or not observed.get('argv') or observed['argv'][0] != plan['argv'][0]
                or sha(Path(plan['argv'][0]).resolve()) != plan['binary_sha256']
                or not observed.get('completed_at')):
            raise ValueError('protected model outcome request/subject/snapshot mismatch')
        return observed

    def _record_model_identity(self, state, attempt, observed):
        role = attempt.get('actor', attempt['stage'])
        attempt.update(execution_identity(state['model_bindings'][role], observed))
        if observed:
            attempt['request_hash'] = observed['request_hash']
            attempt['observer_snapshot_sha256'] = observed['snapshot_sha256']
        if attempt['model_identity'] != 'conflict':
            return False
        conflict = {'execution':attempt['execution'], 'role':role, 'reason':attempt['model_identity_reason']}
        state.update(state='blocked', wait_reason='model_identity', technical_verdict='rejected',
                     pending_decision=None, model_conflict=conflict)
        state.pop('recovered_result', None)
        self._event(state, 'substantive', 'model_identity_conflict', **conflict)
        self._save(state['change'], state)
        return True

    def _pending_model_conflict(self, state):
        if state.get('model_conflict'):
            return True
        checkpoint = state.get('checkpoint') or {}
        if not checkpoint.get('request_hash') or not state.get('model_bindings'):
            return False
        try:
            observed = self._model_outcome(state)
        except (OSError, ValueError, KeyError):
            return False
        role = checkpoint['actor']
        if execution_identity(state['model_bindings'][role], observed)['model_identity'] != 'conflict':
            return False
        attempt = next((item for item in reversed(state['attempts'])
                        if item.get('execution') == checkpoint['execution']),None)
        if attempt is None:
            raise ValueError('protected model outcome has no matching attempt')
        return self._record_model_identity(state, attempt, observed)

    def _require_no_model_conflict(self, state):
        if self._pending_model_conflict(state):
            raise ValueError('model_identity conflict blocks this checkpoint')

    def _safe_target(self, value):
        path = Path(value)
        if path.is_absolute() or '..' in path.parts or not path.parts:
            raise ValueError('target outside scope: ' + value)
        parts=tuple(part.casefold() for part in path.parts)
        if (parts[0] in ('.git','.codex','openspec','requirements','handoffs')
                or 'tests' in parts
                or parts[:2] in (('.claude','agents'),('.claude','skills'))
                or parts[-1] in ('chain.env','agents.md','skill.md','project.md','calibration.md','handoff.md')):
            raise ValueError('protected canonical input target: ' + value)
        target = self.root / path
        if target.is_dir():raise ValueError('target must name an exact file')
        if any(p.is_symlink() for p in [target,*target.parents] if p.is_relative_to(self.root)):
            raise ValueError('symlink target: ' + value)
        if not target.resolve().is_relative_to(self.root):
            raise ValueError('target escapes root')
        return str(target)

    def _covered_target(self, value):
        target=Path(self._safe_target(value))
        cpp = target.suffix.lower() in ('.c','.cc','.cpp','.cxx','.h','.hh','.hpp','.hxx','.ixx','.tpp')
        if cpp and self.profile_name != 'cpp':
            raise ValueError('C++ target requires explicit cpp profile')
        if self.profile_name == 'cpp' and not cpp:
            raise ValueError('cpp profile accepts only C/C++ source and header targets')
        for name in self.profile.get('code_paths',[]):
            base=self.root/name
            if Path(name).is_absolute() or '..' in Path(name).parts:raise ValueError('invalid profile scope')
            if (target == base or (base.is_dir() or name in self.profile.get('optional_code_paths', []))
                    and target.is_relative_to(base)):return str(target)
        raise ValueError('target outside checked profile scope: '+value)

    def prepare(self, change, targets=None):
        bindings, identity_hash = self._model_preflight()
        contract = load_contract(self._proposal(change))
        if targets is None:
            scope = re.search(r'## Scope\s*```json\s*(.*?)```',(self._proposal(change).parent/'tasks.md').read_text(),re.S)
            if scope:
                targets = json.loads(scope[1])
            else:
                scope_path = self.root / 'handoffs/current' / change.split('-')[0] / 'implementation-targets.json'
                targets = json.loads(scope_path.read_text())['target_files']
        safe_targets = [self._covered_target(t) for t in targets]
        if not safe_targets or len(set(safe_targets)) != len(safe_targets):
            raise ValueError('empty/duplicate targets')
        with self._lock(change):
            if (self._dir(change)/'state.json').exists():
                state = self._read(change)
                if state['contract_hash'] != contract['contract_hash'] or state['targets'] != safe_targets:
                    raise ValueError('prepare would replace pinned checkpoint')
                self._model_preflight(state)
                self._observer_snapshot(change,state)
                return self._public(state)
            # Real repositories must have a clean Git base. Fixture injection is never admission.
            if not self.injected and self.git('status','--porcelain','--untracked-files=all').strip():
                raise ValueError('prepare requires clean Git base')
            output = self.root/'handoffs/current'/change.split('-')[0]/'runtime-output'
            output.mkdir(parents=True,exist_ok=True)
            state = {'change':change,'state':'waiting','contract_hash':contract['contract_hash'],'contract_files':contract['files'],
                     'profile':self.profile_name,
                     'requirement_ids':[r['id'] for r in contract['requirements']], 'targets':safe_targets,
                     'base':self.git('rev-parse','HEAD').strip(), 'registry_hash':sha(self.registry_path),
                     'models':{r:self.config.get('MODEL_'+r.upper()) for r in ROLES},
                     'model_bindings':bindings, 'model_aliases':self.registry['model_identity']['bindings'],
                     'model_identity_hash':identity_hash,
                     'attempts':[], 'events':[], 'decisions':[], 'receipts':[], 'probes':[],
                     'dispatches':0,'rounds':1,'stage':'critic','checkpoint':None,'wait_reason':'owner',
                     'pending_decision':None,'acceptance_verified':False,'transition_kinds':['substantive','infrastructure','mechanical'],
                     'unknown_cost':True,'gpt_units':'credits','output':str(output),'audit_location':str(self._audit_directory(change)),
                     'test_only':self.injected}
            state['observer_snapshot']=self._install_observer(change)
            state['pending_decision'] = self._pending(state,'business')
            self._event(state,'mechanical','prepared')
            self._save(change,state)
            return self._public(state)

    def _model_pair(self, state):
        if state.get('model_conflict'):
            return None
        selected = {}
        review_receipt = state.get('gate_results',{}).get('reviewer',{}).get('receipt_hash')
        for role in ('producer', 'reviewer'):
            gate = state.get('gate_results', {}).get(role, {})
            if gate.get('technical_verdict') != 'passed' or gate.get('transition') != 'allowed':
                return None
            attempt = next((item for item in reversed(state['attempts'])
                            if item.get('execution')==gate.get('execution') and item.get('stage')==role), None)
            if not attempt or attempt.get('model_identity') not in ('declared', 'observed'):
                return None
            selected[role] = attempt
        subject = self._subject()
        producer, reviewer = selected['producer'], selected['reviewer']
        if (producer.get('after_subject') != subject or reviewer.get('before_subject') != subject
                or reviewer.get('after_subject') != subject
                or reviewer.get('producer_execution') != producer['execution']):
            return None
        receipt = next((item for item in state['receipts'] if item.get('receipt_hash')==review_receipt
                        and item.get('actor')=='reviewer' and item.get('technical_verdict')=='passed'),None)
        if not receipt or not self.receipt_current(state['change'],receipt):
            return None
        pair = {role:{key:attempt[key] for key in ('model', 'id', 'family', 'model_identity')}
                for role,attempt in selected.items()}
        pair['model_identity'] = ('observed' if all(item['model_identity']=='observed'
                                                    for item in pair.values()) else 'declared')
        return pair

    def _public(self, state):
        result={k:v for k,v in state.items()
                if k not in ('decisions', 'model_pair', 'model_bindings', 'model_aliases', 'recovered_result',
                             'previous_model_cycles')}
        location=str(self._audit_directory(state['change']))
        if state.get('audit_location')!=location:
            result['previous_audit_location']=state.get('audit_location')
        result['audit_location']=location
        result['unavailable_profiles']=self.unavailable_profiles
        result['owner_interventions']=len(state['decisions'])
        result['technical_verdict']=state.get('technical_verdict','unobserved')
        result['transition']='owner_required' if state.get('pending_decision') else 'allowed' if state['state'] in ('ready','archive_ready','complete') else 'blocked'
        result['gate_results']=state.get('gate_results',{})
        pair = self._model_pair(state)
        if pair:
            result['model_pair'] = pair
        return result

    def status(self, change):
        with self._lock(change,blocking=False) as acquired:
            state = self._read(change)
            if not state.get('model_identity_hash'):
                return self._public(state)
            if acquired and self._pending_model_conflict(state):
                return self._public(state)
            if state['state'] == 'running' and acquired:
                state['state'] = 'interrupted'
                self._event(state,'infrastructure','observer_lost')
                self._save(change,state)
            # Status is read-only except recording observed interruption. It never polls a model.
            return self._public(state)

    def _fresh(self, state):
        for target in state['targets']:
            self._covered_target(str(Path(target).relative_to(self.root)))
        contract = load_contract(self._proposal(state['change']))
        if contract['contract_hash'] != state['contract_hash'] or sha(self.registry_path) != state['registry_hash']:
            raise ValueError('pinned contract/check policy changed')
        if state['models'] != {r:self.config.get('MODEL_'+r.upper()) for r in ROLES}:
            raise ValueError('pinned model policy changed')
        self._model_preflight(state)

    def record_decision(self, change, decision):
        with self._lock(change,blocking=False) as acquired:
            if not acquired:
                raise ValueError('active execution cannot register decisions')
            state = self._read(change); self._require_no_model_conflict(state); self._fresh(state)
            if state['state'] in ('running','interrupted'):
                raise ValueError('execution requires reconciliation')
            pending = state.get('pending_decision')
            if (not pending or decision.get('kind') != pending['kind'] or decision.get('subject') != pending['subject']
                    or decision.get('owner') != load_contract(self._proposal(change))['sdd']['Owner']):
                raise ValueError('decision does not bind pending Owner card')
            if pending['card'].get('code_subject')!=self._subject():
                raise ValueError('pending decision code subject changed')
            if decision['kind'] in ('acceptance','archive') and pending['card'].get('material_hash')!=load_contract(self._proposal(change))['material_hash']:
                raise ValueError('pending decision material changed')
            source = self.source_reader(decision.get('source',{}))
            if not valid_source(source,decision['source']):
                raise ValueError('unverified Owner source')
            if not self.injected:
                # Structured UI answer includes the exact question shown to the Owner.
                text = source['text']
                match = re.fullmatch(r'\s*<send_user_message_question_reply>\s*(.*?)\s*</send_user_message_question_reply>\s*',text,re.S)
                if not match:
                    raise ValueError('need Owner response to exact pending decision card')
                answers = json.loads(match[1])
                if (len(answers)!=1 or answers[0].get('question') != pending['question']
                        or answers[0].get('answer') != 'Approve ' + pending['subject']):
                    raise ValueError('Owner response does not authorize exact card')
            if decision['kind']=='exception':
                card=pending['card']
                receipt=next((r for r in state['receipts'] if r['receipt_hash']==card['receipt_hash']),None)
                bound={**decision,**{k:card[k] for k in ('contract_hash','gate','receipt_hash','requirement_ids','debt')},'actions':[card['action']]}
                result=evaluate_gate({'gate':'nfr','technical_verdict':'rejected','receipt_hash':card['receipt_hash'],'requirement_ids':card['requirement_ids']},
                    {**card,'exception_gates':['nfr']},bound,source_reader=self.source_reader,debt_reader=self._debt)
                if not receipt or not self.receipt_current(change,receipt) or result['transition']!='allowed':
                    raise ValueError('NFR exception no longer applicable')
                state['nfr_exception']={'decision':bound,'result':result,'subject':self._subject()}
                state['technical_verdict']='rejected'
                state.setdefault('gate_results',{})['nfr']=result
                state['stage']='conformance' if 'conformance' in self.profile['gates'] else 'security' if 'security' in self.profile['gates'] else 'docwriter'
            state['decisions'].append({**decision,'verified_source':source,'card':pending['card'],'registered_at':now()})
            state['pending_decision']=None; state['state']='ready'; state['wait_reason']=None
            if decision['kind']=='archive':
                state['state']='archive_ready'
            if decision['kind']=='acceptance':
                if not self._acceptance_current(state) or not self._release_ready(state):
                    raise ValueError('acceptance checks incomplete')
                state['accepted_subject']=self._subject()
                state['accepted_material_hash']=load_contract(self._proposal(change))['material_hash']
                state['pending_decision']=self._pending(state,'archive'); state['state']='waiting'
            self._event(state,'mechanical','owner_decision',decision_kind=decision['kind'],subject=decision['subject'])
            self._save(change,state)
            return self._public(state)

    def _debt(self, ref):
        name=ref.get('path','')
        if not name.startswith('tasks/') or Path(name).is_absolute() or '..' in Path(name).parts:
            raise ValueError('debt must be a local maintenance task')
        path=self.root/name
        if path.is_symlink() or not path.resolve().is_relative_to(self.root):
            raise ValueError('invalid debt path')
        text=path.read_text()
        if not re.search(r'^## Spec ref\s*$',text,re.M):
            raise ValueError('debt lacks Spec ref')
        labels=r'(?:Status|Состояние|Статус)'
        candidates=[line for line in text.splitlines()
                    if re.match(r'^[ \t]*(?:[-*][ \t]+)?(?:\*\*)?'+labels+r'\b',line,re.I)]
        status=None
        if len(candidates)==1:
            status=re.fullmatch(r'[ \t]*(?:[-*][ \t]+)?(?:\*\*'+labels+r':\*\*|'+labels+r':)[ \t]*(.*?)[ \t]*',candidates[0],re.I)
        # Only a complete status token (optionally followed by a sentence) is open.
        # Duplicate declarations and malformed/unknown values remain closed.
        opened=bool(status and re.fullmatch(r'(?:open|открыта|открыто)(?:\.(?:[ \t]+.*)?)?',status[1],re.I))
        return {'status':'open' if opened else 'closed',
                'revision':sha(path),'requirement_ids':sorted(set(re.findall(r'REQ-[0-9]+-[0-9]+',text)))}

    def request_exception(self, change, binding):
        """Trusted coordinator proposes a narrow card; never accepts model-made waivers."""
        with self._lock(change,blocking=False) as acquired:
            if not acquired:raise ValueError('active execution')
            state=self._read(change);self._require_no_model_conflict(state);self._fresh(state)
            receipt=next((r for r in reversed(state['receipts']) if r['receipt_hash']==binding.get('receipt_hash')),None)
            if (not receipt or receipt['actor']!='nfr' or receipt['technical_verdict']!='rejected'
                    or not self.receipt_current(change,receipt) or receipt['test_only']
                    or binding.get('actions')!=['continue-after-nfr']):
                raise ValueError('only a current observed NFR rejection can be excepted')
            debt=self._debt(binding['debt'])
            requirements=receipt['requirement_ids']
            if debt['status']!='open' or debt['revision']!=binding['debt']['revision'] or set(debt['requirement_ids'])!=set(requirements):
                raise ValueError('exception debt binding mismatch')
            card={'kind':'exception','contract_hash':state['contract_hash'],'action':'continue-after-nfr',
                  'requirement_ids':requirements,'gate':'nfr','receipt_hash':receipt['receipt_hash'],
                  'debt':binding['debt'],'code_subject':self._subject(),'nonce':uuid.uuid4().hex}
            state['pending_decision']={'kind':'exception','subject':digest(card),'card':card,'question':json.dumps(card,sort_keys=True,ensure_ascii=False)}
            state.update(state='waiting',wait_reason='owner');self._save(change,state)
            return self._public(state)

    def wait(self, change, reason):
        if reason not in ('owner','rate_limited','no_progress','budget_limit','environment'):
            raise ValueError('unknown wait reason')
        with self._lock(change):
            state=self._read(change); self._require_no_model_conflict(state)
            state.update(state='waiting',wait_reason=reason)
            state['checkpoint']=state.get('checkpoint') or {'subject':self._subject(),'reason':reason,'time':now()}
            self._event(state,'mechanical','wait',reason=reason); self._save(change,state)
            return self._public(state)

    def resume(self, change, reason):
        if not reason.strip():
            raise ValueError('reconciliation reason required')
        with self._lock(change,blocking=False) as acquired:
            if not acquired:
                raise ValueError('observer still owns execution lock')
            state=self._read(change); self._require_no_model_conflict(state); self._fresh(state)
            checkpoint=state.get('checkpoint')
            if checkpoint and checkpoint['subject'] != self._subject():
                if checkpoint.get('stage')!='producer':
                    raise ValueError('checkpoint inputs changed')
                after=self._model_outcome(state)
                if after.get('after_subject')!=self._subject():raise ValueError('completed producer output changed')
                self._check_source_scope(state)
            if state['state'] in ('interrupted','running'):
                # Only the independent native exit observer can reconcile a lost coordinator.
                execution=checkpoint.get('execution') if checkpoint else None
                if not execution or not re.fullmatch(r'[a-f0-9]{32}',execution):
                    raise ValueError('missing execution identity')
                observed=self._model_outcome(state)
                if observed.get('exit_code') is None:
                    raise InterruptedError('native model exit is still unresolved')
                if observed.get('after_subject') != self._subject():
                    raise ValueError('protected model outcome no longer matches output subject')
                if checkpoint.get('stage')=='provider_probe':
                    # A completed QA child is not a Critic/Producer result. Record
                    # reconciliation without manufacturing its guard receipt.
                    if not observed.get('infrastructure_error') and (
                            sha(observed['raw_log'])!=observed['log_sha256']
                            or sha(Path(observed['argv'][0]).resolve())!=observed['binary_sha256']):
                        raise ValueError('provider QA observation changed')
                    state['attempts'][-1].update(finished_at=observed['completed_at'],reconciled_exit_code=observed['exit_code'])
                    state.update(state='waiting',wait_reason='environment',checkpoint=None)
                    self._event(state,'infrastructure','provider_qa_reconciled_without_admission',execution=execution,reason=reason)
                    self._save(change,state)
                    return self._public(state)
                output = Path(self.policy(change, checkpoint['stage'])['output'])
                result = self._observed_result(observed, output)
                if not result.get('wait_reason'):
                    result = validate_role_claim(result, state['models'][checkpoint['stage']])
                state['recovered_result'] = result
                self._event(state,'infrastructure','execution_reconciled',execution=execution,reason=reason)
            if state.get('wait_reason') == 'budget_limit' and (state['dispatches']>=12 or state['rounds']>5):
                raise ValueError('budget checkpoint cannot be reset by resume')
            state.update(state='waiting' if state['pending_decision'] else 'ready',wait_reason='owner' if state['pending_decision'] else None)
            self._event(state,'mechanical','resumed',reason=reason); self._save(change,state)
            return self._public(state)

    def next(self, change, targets=None):
        with self._lock(change,blocking=False) as acquired:
            if not acquired:
                observed=self._public(self._read(change))
                if observed['state']=='ready':
                    observed.update(state='running',phase='coordinator_preparing')
                return observed
            state=self._read(change)
            if targets is not None:
                return self._restart_model_cycle(change, state, targets)
            if self._pending_model_conflict(state):
                return self._public(state)
            self._model_preflight(state)
            if state['state']=='running':
                state['state']='interrupted'; self._event(state,'infrastructure','observer_lost'); self._save(change,state)
            if state['state'] in ('waiting','interrupted','complete') or state.get('pending_decision'):
                return self._public(state)
            self._fresh(state)
            while state['state']=='ready':
                if state['dispatches']>=12 or state['rounds']>5:
                    state.update(state='waiting',wait_reason='budget_limit'); break
                recovered=state.pop('recovered_result',None)
                stage=state['stage']; execution=state['checkpoint']['execution'] if recovered else uuid.uuid4().hex
                nfr_receipt = None
                if self.profile_name == 'cpp' and stage == 'nfr':
                    nfr_receipt = self._current_cpp_nfr(change, state)
                    if nfr_receipt is None:
                        state.update(state='waiting', wait_reason='environment', technical_verdict='unobserved')
                        state.setdefault('gate_results', {})['nfr'] = {
                            'technical_verdict': 'unobserved', 'transition': 'blocked',
                            'reason': 'C++ NFR requires a current paired measurement',
                        }
                        self._event(state, 'infrastructure', 'cpp_measurement_required')
                        break
                if recovered:
                    self._model_outcome(state)
                else:
                    state['checkpoint']={'subject':self._subject(),'execution':execution,'stage':stage,'actor':stage,'time':now()}
                state['state']='running'
                if recovered:
                    attempt=next(a for a in state['attempts'] if a.get('execution')==execution)
                else:
                    attempt={'execution':execution,'stage':stage,'started_at':now(),'cost':None,'cost_unit':'unknown', 'kind':'substantive'}
                    attempt.update(execution_identity(state['model_bindings'][stage],{}))
                    state['attempts'].append(attempt); state['dispatches']+=1
                self._save(change,state)
                request={'change':change,'execution':execution,'policy':self.policy(change,stage),'contract':str(self._proposal(change)), 'output':str(Path(state['output'])/execution)}
                try:
                    observed = {}
                    if recovered:
                        self._check_role_evidence(recovered, Path(request['policy']['output']))
                        result=recovered
                        observed=self._model_outcome(state)
                    else:
                        with self._execution_streams(state,execution):
                            result=self.executor(stage,request)
                        if self.executor == self._execute:
                            state['checkpoint']=self._read(change)['checkpoint']
                            try:
                                observed=self._model_outcome(state)
                            except (ValueError,KeyError) as error:
                                raise InterruptedError('protected model exit cannot be reconciled') from error
                            if self._record_model_identity(state, attempt, observed):
                                break
                            if observed.get('exit_code') is None:
                                raise InterruptedError('native model exit is still unresolved')
                            result=self._observed_result(observed, Path(request['policy']['output']))
                    if not isinstance(result,dict):
                        raise ValueError('unobserved execution result')
                    if not observed or not result.get('wait_reason'):
                        result=validate_role_claim(result, state['models'][stage])
                    if self._record_model_identity(state, attempt, observed):
                        break
                    current_subject = self._subject()
                    after_subject = observed.get('after_subject') if observed else current_subject
                    if after_subject != current_subject:
                        raise ValueError('protected model outcome no longer matches output subject')
                    attempt.update(before_subject=state['checkpoint']['subject'], after_subject=after_subject)
                    if stage=='reviewer':
                        attempt['producer_execution']=state.get('gate_results',{}).get('producer',{}).get('execution')
                    attempt.update(finished_at=now(),result=result)
                    self._fresh(state)
                    if stage=='producer':self._check_source_scope(state)
                    if stage!='producer' and state['checkpoint']['subject']!=self._subject():
                        raise ValueError('read-only stage changed source scope')
                    # Apply the same dominance rule on the execution path. A
                    # positive claim or wait flag never waives a negative result.
                    verdict=evaluate_gate({**result,'gate':stage},{})['technical_verdict']
                    if result.get('questions'):
                        verdict='rejected'
                    if nfr_receipt is not None and nfr_receipt['technical_verdict'] == 'rejected':
                        verdict = 'rejected'
                    if result.get('wait_reason') and verdict!='rejected':
                        state.update(state='waiting',wait_reason=result['wait_reason']); attempt['kind']='infrastructure'; break
                    receipt = nfr_receipt
                    if receipt is not None:
                        if not self.receipt_current(change, receipt):
                            raise ValueError('C++ NFR measurement changed during review')
                    elif stage in ('reviewer','conformance','nfr','security'):
                        receipt=self._verify(change,stage,state)
                        if receipt['technical_verdict']=='rejected':verdict='rejected'
                    state['technical_verdict']=verdict
                    permitted_na=(verdict=='not_applicable' and self.profile.get('gate_applicability',{}).get(stage)=='not_applicable')
                    state.setdefault('gate_results',{})[stage]={'technical_verdict':verdict,
                        'transition':'allowed' if verdict=='passed' or permitted_na else 'blocked',
                        'execution':execution,'receipt_hash':receipt['receipt_hash'] if receipt else None}
                    if nfr_receipt is not None:
                        state['gate_results'][stage]['performance_verdict'] = nfr_receipt['technical_verdict']
                    elif 'performance_verdict' in result:
                        state['gate_results'][stage]['performance_verdict']=result['performance_verdict']
                    if verdict!='passed' and not permitted_na:
                        state.update(state='waiting',wait_reason='no_progress')
                        if verdict=='rejected':
                            self._event(state,'substantive','rejected',stage=stage); state['rounds']+=1
                            if stage!='critic':
                                state['stage']='producer';state['findings']=result
                        break
                    if stage=='producer':
                        state['gate_results'].pop('reviewer',None)
                    state['checkpoint']=None; state['state']='ready'
                    if stage=='critic':
                        state['stage']='producer';state['pending_decision']=self._pending(state,'architecture');state['state']='waiting'; break
                    if stage=='explainer':
                        if not self.injected:
                            explanation=Path(self.policy(change,'explainer')['output'])/'acceptance.md'
                            if explanation.is_symlink() or not explanation.is_file() or not explanation.read_text().strip():
                                raise ValueError('independent acceptance.md output missing')
                            canonical=self._proposal(change).parent/'acceptance.md'
                            canonical.write_bytes(explanation.read_bytes())
                            state['acceptance_hash']=sha(canonical)
                            state['acceptance_material_hash']=load_contract(self._proposal(change))['material_hash']
                        state['acceptance_verified']=self._acceptance_current(state)
                        state['pending_decision']=self._pending(state,'acceptance');state['state']='waiting';break
                    sequence=['producer','reviewer']+[g for g in self.profile['gates'] if g!='reviewer']+['docwriter','explainer']
                    state['stage']=sequence[sequence.index(stage)+1]
                    self._event(state,'mechanical','stage_completed',stage=stage)
                    self._save(change,state)
                except InterruptedError as error:
                    state['checkpoint']=self._read(change)['checkpoint']
                    if self._pending_model_conflict(state):
                        break
                    state['state']='interrupted';attempt.update(error=str(error),kind='infrastructure');break
                except (OSError,ValueError,subprocess.SubprocessError) as error:
                    state['checkpoint']=self._read(change)['checkpoint']
                    if self._pending_model_conflict(state):
                        break
                    state.update(state='waiting',wait_reason='environment');attempt.update(error=str(error),kind='infrastructure');break
            self._save(change,state)
            return self._public(state)

    def _restart_model_cycle(self, change, state, targets):
        if not self._pending_model_conflict(state):
            raise ValueError('explicit model restart requires a blocked model identity checkpoint')
        bindings, identity_hash = self._model_preflight()
        contract = load_contract(self._proposal(change))
        if (bindings==state['model_bindings'] and self.registry['model_identity']['bindings']==state['model_aliases']
                and contract['contract_hash']==state['contract_hash']):
            raise ValueError('model restart requires a changed contract or model binding')
        if state['dispatches']>=12 or state['rounds']>=5:
            raise ValueError('model restart has no remaining budget')
        safe_targets = [self._covered_target(target) for target in targets]
        if not safe_targets or len(safe_targets)!=len(set(safe_targets)):
            raise ValueError('empty/duplicate targets')
        if not self.injected and self.git('status','--porcelain','--untracked-files=all').strip():
            raise ValueError('model restart requires a clean Git base')
        old = {'model_identity_hash':state['model_identity_hash'], 'contract_hash':state['contract_hash']}
        for key in ('model_conflict', 'decisions', 'gate_results', 'receipts', 'probes'):
            old[key] = state.pop(key, None)
        state.setdefault('previous_model_cycles',[]).append(old)
        for key in ('acceptance_hash','acceptance_material_hash','accepted_material_hash',
                    'accepted_subject','recovered_result','nfr_exception','findings'):
            state.pop(key,None)
        state.update(state='waiting',stage='critic',wait_reason='owner',checkpoint=None,
                     decisions=[],receipts=[],probes=[],gate_results={},technical_verdict='unobserved',
                     contract_hash=contract['contract_hash'],contract_files=contract['files'],
                     requirement_ids=[requirement['id'] for requirement in contract['requirements']],
                     targets=safe_targets,registry_hash=sha(self.registry_path),
                     base=self.git('rev-parse','HEAD').strip(),rounds=state['rounds']+1,
                     models={role:self.config.get('MODEL_'+role.upper()) for role in ROLES},
                     model_identity_hash=identity_hash,model_bindings=bindings,
                     model_aliases=self.registry['model_identity']['bindings'],acceptance_verified=False)
        state['observer_snapshot'] = self._install_observer(change)
        state['pending_decision'] = self._pending(state,'business')
        self._event(state,'mechanical','model_cycle_reprepared',previous_execution=old['model_conflict']['execution'])
        self._save(change,state)
        return self._public(state)

    @contextlib.contextmanager
    def _execution_streams(self, state, execution):
        # Children must not retain the operator CLI pipe when its observer dies.
        # Production subprocesses also get explicit files in _execute.
        saved=[]; streams=[]
        try:
            for fd, suffix in ((1,'stdout'),(2,'stderr')):
                saved.append((fd,os.dup(fd)))
                stream=open(Path(state['output'])/(execution+'-executor.'+suffix),'ab',buffering=0)
                streams.append(stream);os.dup2(stream.fileno(),fd)
            yield
        finally:
            for fd, duplicate in saved:
                os.dup2(duplicate,fd);os.close(duplicate)
            for stream in streams:stream.close()

    def _check_source_scope(self, state):
        allowed={str(Path(p).relative_to(self.root)) for p in state['targets']}
        changed=set(self.git('diff','--name-only','-z',state['base']).split('\0'))
        changed.update(self.git('ls-files','--others','--exclude-standard','-z').split('\0'))
        changed.discard('')
        if changed-allowed:
            raise ValueError('source writes outside role scope: '+str(sorted(changed-allowed)))
        for name in allowed:self._safe_target(name)

    def _subject(self):
        # Include tracked and untracked content, modes and symlink text; exclude only output and late explanation.
        files=self.git('ls-files','-co','--exclude-standard','-z').split('\0')
        data={}
        for name in sorted(set(files)-{''}):
            if name.startswith('handoffs/') or name.endswith('/acceptance.md'):
                continue
            p=self.root/name
            data[name]=[p.lstat().st_mode,os.readlink(p) if p.is_symlink() else sha(p)] if p.exists() or p.is_symlink() else None
        return digest({'base':self.git('rev-parse','HEAD').strip(),'files':data})

    def _input_hash(self):
        names=set(self.profile.get('code_paths',[]))
        for check in self._checks():names.update(check.get('inputs',[]))
        content={}
        for name in sorted(names):
            path=self.root/name
            if Path(name).is_absolute() or '..' in Path(name).parts or not path.resolve().is_relative_to(self.root):
                raise ValueError('registered dependency escapes root')
            if not path.exists() and not path.is_symlink() and name in self.profile.get('optional_code_paths', []):
                continue
            paths=sorted(path.rglob('*')) if path.is_dir() else [path]
            for item in paths:
                if item.is_symlink():
                    if not item.resolve().is_relative_to(self.root) or not item.resolve().is_file():
                        raise ValueError('unresolved symlink dependency: '+str(item))
                    content[str(item.relative_to(self.root))]=[os.readlink(item),sha(item.resolve())]
                    continue
                if item.is_file():
                    if item.name=='acceptance.md':continue
                    content[str(item.relative_to(self.root))]=sha(item)
                elif not item.exists():
                    raise ValueError('missing registered dependency: '+str(item))
        return digest(content)

    def _environment(self):
        binaries={}
        for argv in [c['argv'] for c in self._checks()]+[a for c in self._checks() for a in c.get('environment',[])]:
            executable=shutil.which(argv[0])
            if not executable:raise ValueError('missing check tool: '+argv[0])
            binaries[argv[0]]=sha(Path(executable).resolve())
        data={'python':sys.version,'platform':list(os.uname()),'inputs':self._input_hash(),'binaries':binaries,'registry':sha(self.registry_path), 'env':{k:os.environ.get(k) for k in ('PATH','LANG','LC_ALL','CXX','CC','CMAKE_BUILD_TYPE')}}
        if self.profile_name == 'cpp':
            from workflow_cpp import toolchain_identity
            data['cpp_toolchain'] = toolchain_identity(self.root)
        return digest(data)

    def _checks(self):
        checks=self.profile['checks']
        seen=set()
        for check in checks:
            if check['id'] in seen or not check.get('argv') or not all(isinstance(x,str) for x in check['argv']):
                raise ValueError('invalid registered check')
            actors = check.get('actors')
            if actors is not None and (not isinstance(actors,list) or not actors or any(a not in ROLES for a in actors)):
                raise ValueError('invalid registered check actors')
            timeout = check.get('timeout', 600)
            maximum = 3600 if self.profile_name == 'cpp' and check['id'] == 'cpp-nfr' else 1800
            if type(timeout) is not int or not 1 <= timeout <= maximum:
                raise ValueError('invalid registered check timeout')
            seen.add(check['id'])
        return checks

    def verify(self, change, actor='reviewer'):
        with self._lock(change):
            state=self._read(change);self._require_no_model_conflict(state);self._fresh(state)
            if self.profile_name == 'cpp' and actor == 'nfr' and self._checks_for(actor):
                if (state['stage'] != 'nfr' or state['state'] not in ('ready', 'waiting')
                        or state.get('pending_decision')):
                    raise ValueError('C++ NFR measurement requires a change at the NFR stage')
                receipt = self._verify_cpp_nfr(change, state)
                if (receipt['technical_verdict'] in ('passed', 'rejected')
                        and state.get('wait_reason') == 'environment'
                        and state.get('gate_results', {}).get('nfr', {}).get('technical_verdict') == 'unobserved'):
                    state.update(state='ready', wait_reason=None)
            else:
                receipt = self._verify(change,actor,state)
            self._save(change,state)
            return receipt

    def _checks_for(self, actor):
        return [check for check in self._checks() if actor in check.get('actors', ROLES)]

    def _missing_cpp_measurement(self, actor):
        return self.profile_name == 'cpp' and actor == 'nfr' and not self._checks_for(actor)

    def _current_cpp_nfr(self, change, state):
        receipt = next((entry for entry in reversed(state['receipts']) if entry['actor'] == 'nfr'), None)
        if (receipt and receipt.get('measurement') and receipt['technical_verdict'] in ('passed', 'rejected')
                and (state['test_only'] or not receipt['test_only']) and self.receipt_current(change, receipt)):
            return receipt
        return None

    def _cpp_nfr_command(self, change, state, check, scratch):
        on_mac = sys.platform == 'darwin'
        deadline = time.monotonic() + check['timeout']

        def external_power():
            return (not on_mac or subprocess.check_output(['/usr/bin/pmset', '-g', 'batt'], text=True)
                    .splitlines()[:1] == ["Now drawing from 'AC Power'"])

        def run(argv, output, extra_env):
            if not external_power():
                raise ValueError('C++ NFR requires external power')
            env = self._tool_env(state, 'nfr', check_output=output)
            command = self.sandbox_command(change, 'nfr', argv, check_output=output)
            with subprocess.Popen(command, cwd=self.root, env={**env, **extra_env},
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  text=True, start_new_session=True) as task:
                wake = None
                try:
                    if on_mac:
                        wake = subprocess.Popen(['/usr/bin/caffeinate', '-is', '-w', str(task.pid)])
                    while True:
                        remaining = deadline - time.monotonic()
                        try:
                            wait = min(10, remaining) if on_mac else remaining
                            stdout, stderr = task.communicate(timeout=max(0, wait))
                            break
                        except subprocess.TimeoutExpired:
                            if time.monotonic() >= deadline:
                                raise
                            if not external_power():
                                raise ValueError('external power lost during C++ NFR')
                finally:
                    with contextlib.suppress(ProcessLookupError):
                        os.killpg(task.pid, signal.SIGKILL)
                    if wake is not None:
                        if wake.poll() is None:
                            wake.terminate()
                        wake.wait()
            if not external_power():
                raise ValueError('external power lost during C++ NFR')
            return task.returncode, stdout, stderr

        build_exit, build_stdout, build_stderr = run(check['argv'], scratch, {'AEF_NFR_BASE': state['base']})
        result = {'argv': check['argv'], 'build_exit': build_exit, 'exit': None,
                  'stdout': build_stdout, 'stderr': build_stderr}
        if build_exit != 0:
            return result

        # Benchmark workers can write samples and temporary broker data.
        # Both binaries and the build manifest lie outside that write grant.
        raw = scratch / 'raw'
        raw.mkdir()
        benchmark = ['python3', '-B', 'tests/nfr72.py',
                     '--baseline', str(scratch / 'baseline-build/tiny_mq'),
                     '--candidate', str(scratch / 'candidate-build/tiny_mq'),
                     '--out', str(raw)]
        code, stdout, stderr = run(benchmark, raw, {})
        result.update(exit=code, benchmark_argv=benchmark,
                      stdout=build_stdout + stdout, stderr=build_stderr + stderr)
        return result

    def _verify_cpp_nfr(self, change, state):
        from workflow_cpp import source_files, source_identity
        from workflow_nfr import machine_lock, retain

        checks = self._checks_for('nfr')
        if len(checks) != 1 or checks[0]['id'] != 'cpp-nfr':
            raise ValueError('invalid C++ NFR check registration')
        self._check_source_scope(state)
        subject, environment = self._subject(), self._environment()
        candidate = source_identity(source_files(self.root), self.root)
        operator_output = _no_links(Path(state['output']))
        if not operator_output.is_relative_to(self.root / 'handoffs/current'):
            raise ValueError('invalid C++ NFR output scope')
        execution = uuid.uuid4().hex
        log = operator_output / ('check-' + execution + '.json')
        verdict, measurement = 'unobserved', None
        result = {'argv': checks[0]['argv'], 'exit': None, 'stdout': '', 'stderr': ''}
        with machine_lock(), tempfile.TemporaryDirectory(prefix='nfr-build-', dir=operator_output) as work:
            try:
                scratch = Path(work)
                result = self._cpp_nfr_command(change, state, checks[0], scratch)
                if (result['exit'] not in (0, 1) or subject != self._subject()
                        or environment != self._environment()):
                    raise ValueError('C++ NFR command or input validation failed')
                measurement, verdict = retain(scratch, operator_output / ('nfr-' + execution),
                                              state['base'], candidate, result['exit'])
                measurement['path'] = str(Path(measurement['path']).relative_to(self.root))
            except subprocess.TimeoutExpired as error:
                result['stdout'] = (error.stdout or b'').decode(errors='replace')
                result['stderr'] = (error.stderr or b'').decode(errors='replace') + '\nC++ NFR timed out'
            except (OSError, ValueError, KeyError, TypeError, ArithmeticError, subprocess.SubprocessError) as error:
                result['stderr'] += '\n' + str(error)
                verdict, measurement = 'unobserved', None
        log.write_text(json.dumps([result], ensure_ascii=False, indent=2) + '\n')
        receipt = {'actor': 'nfr', 'subject': subject, 'environment_hash': environment, 'log_path': str(log),
                   'log_sha256': sha(log), 'technical_verdict': verdict, 'observed_at': now(),
                   'requirement_ids': state['requirement_ids'], 'test_only': self.injected or state['test_only'],
                   'measurement': measurement}
        receipt['receipt_hash'] = digest(receipt)
        state['receipts'].append(receipt)
        self._event(state, 'mechanical', 'verified', actor='nfr', receipt=receipt['receipt_hash'])
        return receipt

    def _verify(self, change, actor, state):
        if actor not in ROLES:
            raise ValueError('unknown checker')
        subject=self._subject(); environment=self._environment(); results=[]
        log=Path(state['output'])/('check-'+uuid.uuid4().hex+'.json')
        checks = self._checks_for(actor)
        # Product builds use fresh scratch space inaccessible to the model's
        # write policy. NFR requires its own registered measurement.
        missing_measurement = self._missing_cpp_measurement(actor)
        if missing_measurement:
            results.append({'argv': [], 'exit': 1, 'stdout': '',
                            'stderr': 'C++ NFR requires a registered comparable measurement'})
        with contextlib.ExitStack() as cleanup:
            scratch = None
            if self.profile_name == 'cpp' and checks and self.check_runner is None:
                scratch = Path(cleanup.enter_context(tempfile.TemporaryDirectory(
                    prefix='verification-', dir=state['output'])))
            for check in checks:
                for argv in check.get('environment',[])+[check['argv']]:
                    try:
                        if self.check_runner:
                            result=self.check_runner(argv,cwd=self.root)
                        else:
                            command=self.sandbox_command(change,actor,argv,check_output=scratch)
                            result=subprocess.run(command,cwd=self.root,env=self._tool_env(state, actor, check_output=scratch),
                                                  capture_output=True,text=True,timeout=check.get('timeout', 600))
                        results.append({'argv':argv,'exit':result.returncode,'stdout':result.stdout,'stderr':result.stderr})
                    except subprocess.TimeoutExpired as error:
                        def output(value):
                            return value.decode(errors='replace') if isinstance(value, bytes) else value or ''
                        results.append({'argv':argv,'exit':None,'stdout':output(error.stdout),
                                        'stderr':output(error.stderr)+'\nVerification timed out'})
        log.write_text(json.dumps(results,ensure_ascii=False,indent=2)+'\n')
        receipt={'actor':actor,'subject':subject,'environment_hash':environment,'log_path':str(log),'log_sha256':sha(log),
                 'technical_verdict':'passed' if results and all(r['exit']==0 for r in results) and subject==self._subject() and environment==self._environment() else 'rejected',
                 'observed_at':now(),'requirement_ids':state['requirement_ids'],'test_only':self.injected or state['test_only']}
        if receipt['technical_verdict']=='passed' and self.profile.get('gate_applicability',{}).get(actor)=='not_applicable':
            receipt['technical_verdict']='not_applicable'
        if missing_measurement:
            receipt['technical_verdict']='unobserved'
        receipt['receipt_hash']=digest(receipt); state['receipts'].append(receipt)
        self._event(state,'mechanical','verified',actor=actor,receipt=receipt['receipt_hash'])
        return receipt

    def receipt_current(self, change, receipt):
        try:
            state=self._read(change);self._fresh(state)
            if (receipt not in state['receipts'] or receipt['subject'] != self._subject()
                    or receipt['environment_hash'] != self._environment()
                    or sha(_no_links(receipt['log_path'])) != receipt['log_sha256']):
                return False
            if self.profile_name == 'cpp' and receipt['actor'] == 'nfr':
                from workflow_nfr import current
                evidence = receipt.get('measurement')
                return bool(evidence and evidence['base'] == state['base'] and current(self.root, evidence))
            return True
        except (ValueError, OSError, KeyError, TypeError):
            return False

    def policy(self, change, actor):
        if actor not in ROLES:
            raise ValueError('unknown role')
        state=self._read(change)
        model=state['models'].get(actor)
        if not model:
            raise ValueError('missing role model')
        provider, profile, base_url = _FROZEN_HOST['provider_binding'](model)
        _FROZEN_HOST['validate_provider_role'](provider,actor)
        binding = _FROZEN_HOST['provider_binding']
        producer_provider = binding(state['models']['producer'])[0]
        for independent_actor in ('critic', 'reviewer'):
            if binding(state['models'][independent_actor])[0] == producer_provider:
                raise ValueError(f'producer/{independent_actor} provider independence violated')
        output=Path(state['output'])/actor
        writes=[self._covered_target(str(Path(target).relative_to(self.root))) for target in state['targets']] if actor=='producer' else []
        return {'actor':actor,'model':model,'provider':provider,'base_url':base_url,'profile':profile,
                'write_paths':writes+[str(output)], 'write_source_paths':writes,'output':str(output),
                'fresh_session':True,'network_enabled':False,'mcp_enabled':False,
                'proxy_enabled':_FROZEN_HOST['uses_corporate_token'](provider),'approval_escalation':False}

    def _permissions(self, change, actor, check_output=None):
        policy=self.policy(change,actor)
        rights={':minimal':'read',str(self.root):'read',str(self.common):'read',
                '/Library/Developer/CommandLineTools':'read','/opt/homebrew':'read',
                str(self.common/'aef'):'deny',str(self.common/'aef-audit'):'deny',
                str(Path.home()/'.codex'):'deny',str(Path.home()/'.ssh'):'deny',str(Path.home()/'.config/gh'):'deny'}
        for path in ([str(check_output)] if check_output is not None else policy['write_paths']):
            rights[path]='write'
        return 'permissions.aef_stage={filesystem={'+','.join(json.dumps(k)+'='+json.dumps(v) for k,v in rights.items())+'},network={enabled=false}}'

    def _tool_env(self, state, actor='reviewer', check_output=None):
        output=check_output if check_output is not None else Path(state['output'])/actor
        output.mkdir(parents=True,exist_ok=True)
        tmp=output/'tmp';tmp.mkdir(exist_ok=True)
        env={k:v for k,v in os.environ.items() if k in ('PATH','HOME','LANG','LC_ALL','SHELL','USER','LOGNAME','CODEX_HOME')}
        env.update(TMPDIR=str(tmp),TEMP=str(tmp),TMP=str(tmp),PYTHONDONTWRITEBYTECODE='1',GIT_CONFIG_GLOBAL='/dev/null',GIT_CONFIG_NOSYSTEM='1')
        if check_output is not None:
            env['AEF_CHECK_OUTPUT'] = str(check_output)
            if 'AEF_CPP_SDK' in os.environ:
                env['AEF_CPP_SDK'] = os.environ['AEF_CPP_SDK']
        return env

    def sandbox_command(self, change, actor, argv, *, check_output=None):
        """Real native Codex sandbox, with managed policy included. No model call."""
        if not argv or not all(isinstance(a,str) for a in argv):
            raise ValueError('argv array required')
        binary=shutil.which('codex')
        if not binary:
            raise ValueError('codex unavailable; sandbox cannot be widened')
        return [binary,'sandbox','--include-managed-config','-P','aef_stage','-c',self._permissions(change,actor,check_output),'-C',str(self.root),'--',*argv]

    def _load_provider_layer(self, profile, config_home=None):
        return _FROZEN_HOST['load_provider_layer'](profile,config_home)

    @staticmethod
    def _private_file(path, text, mode=0o600):
        fd=os.open(path,os.O_WRONLY|os.O_CREAT|os.O_EXCL,mode)
        with os.fdopen(fd,'w') as stream:
            stream.write(text);stream.flush();os.fsync(stream.fileno())

    @staticmethod
    def _provider_credential(policy):
        if not _FROZEN_HOST['uses_corporate_token'](policy['provider']):
            return None
        key = _FROZEN_HOST['VK_TOKEN_KEY']
        credential = os.fsencode(os.environ.get(key, ''))
        if not _FROZEN_HOST['valid_corporate_token'](credential):
            raise ValueError('corporate provider credential unavailable or invalid')
        return credential

    @contextlib.contextmanager
    def _provider_launch(self, change, actor, command, env):
        # Programmatic host helper; privileged callbacks use the frozen standalone
        # implementation as well, not a new import of this Runtime module.
        policy = self.policy(change, actor)
        with _FROZEN_HOST['provider_launch'](self._dir(change),policy,command,env,self._provider_credential(policy)) as launch:
            yield launch

    def _codex_command(self, change, actor, last_message):
        binary=shutil.which('codex')
        if not binary:
            raise ValueError('codex unavailable')
        version=subprocess.run([binary,'--version'],capture_output=True,text=True)
        if version.returncode or '0.170.0' not in version.stdout:
            raise ValueError('native permissions require validated Codex 0.170.0')
        policy=self.policy(change,actor)
        command=[binary,'exec','--ignore-user-config','--ignore-rules','--json','--model',
                 _FROZEN_HOST['api_model'](policy['model']),'-C',str(self.root),'-o',str(last_message)]
        if policy['profile']:
            command+=['-p',policy['profile']]
        # Real launch uses a minimal private profile, never the arbitrary user profile.
        settings=['default_permissions="aef_stage"', self._permissions(change,actor), 'approval_policy="never"',
                  'features.hooks=false','web_search="disabled"','mcp_servers={}','shell_environment_policy.inherit="none"',
                  'model_provider='+json.dumps(policy['provider'])]
        if policy['provider']=='deepseek':
            # Provider auth stays in the parent/native provider layer; model tools cannot read it.
            settings+=['model_providers.deepseek={name="Direct DeepSeek",base_url="https://api.deepseek.com/",wire_api="responses"}']
        tool_env=self._tool_env(self._read(change),actor)
        # Never propagate provider credentials to the tool subprocess environment.
        settings+=['shell_environment_policy.set={'+','.join(json.dumps(k)+'='+json.dumps(v) for k,v in tool_env.items() if k!='CODEX_HOME')+'}']
        for setting in settings:
            command+=['-c',setting]
        return command+['-']

    def _stage_command(self, change, actor, last_message):
        policy=self.policy(change,actor)
        if policy['provider']!='vk':
            return self._codex_command(change,actor,last_message)
        binary=shutil.which('claude')
        if not binary:
            raise ValueError('Claude Code executable unavailable')
        return [binary]+_FROZEN_HOST['claude_arguments'](policy['model'])

    def _claude_critic_context(self, change, contract, env):
        proposal=self._proposal(change)
        trace=subprocess.run([sys.executable,'-B',str(self.root/'.claude/chain/trace.py'),
                              'sdd',str(proposal)],cwd=self.root,env=env,capture_output=True,text=True,timeout=60)
        if trace.returncode:
            raise ValueError('local trace sdd verification failed: '+trace.stderr.strip()[-1000:])
        sources={}
        for requirement in contract['requirements']:
            for ref in requirement['sources']:
                match=re.fullmatch(r'repo:([^@#]+)@([0-9a-fA-F]{7,40})#([^\s#]+)',ref)
                if not match:
                    raise ValueError('tool-free critic requires pinned repository sources')
                path,revision,_=match.groups()
                sources.setdefault((path,revision),None)
        pinned=''.join('\n\nPinned source '+path+'@'+revision+'\n'+self.git('show',revision+':'+path)
                       for path,revision in sources)
        return ('\nThis is a tool-free session. All pinned sources are supplied inline. The trusted '
                'coordinator ran trace.py sdd on this input: '+trace.stdout.strip()+'. Use the inline '
                'sources and this check result. Return one JSON object with technical_verdict '
                '("passed" for clean, "rejected" for all open questions), questions and summary. '
                'Each question has id, question, quote, options (including "other") and answer_goes_to. '
                'Do not include evidence paths.'+pinned)

    def _execute(self, actor, request):
        change=request['change']; state=self._read(change); self._fresh(state);policy=self.policy(change,actor)
        output=Path(policy['output']);output.mkdir(parents=True,exist_ok=True)
        # Native sandbox denial checks are prerequisites to any business-data dispatch.
        if not self._smokes_current(state):
            raise ValueError('real native receipts for all pinned providers required before business dispatch')
        self._local_guard(change,actor,request['execution'])
        self._save(change,state)
        role={'critic':'spec-critic','docwriter':'doc-writer','conformance':'specialist-conformance','security':'specialist-security','nfr':'specialist-nfr'}.get(actor,actor)
        role_path=self.root/'.claude/agents'/(role+'.md')
        if not role_path.is_file():
            raise ValueError('missing role instruction: '+str(role_path))
        contract=load_contract(self._proposal(change))
        # Reviewer receives canonical inputs and own checks, never author narrative.
        prompt=role_path.read_text()+'\nCanonical contract:\n'+contract['text']+'\nSource coordinates:\n'+json.dumps(contract['line_map'])
        if actor=='producer' and state.get('findings'):
            prompt+='\nIndependent findings to correct:\n'+json.dumps(state['findings'],ensure_ascii=False)
        if actor=='explainer':
            prompt+='\nWrite the independent explanation to '+str(output/'acceptance.md')+'. Checks and observed results: '+json.dumps(state['receipts'],ensure_ascii=False)
        if actor == 'nfr' and self.profile_name == 'cpp':
            measurement = self._current_cpp_nfr(change, state)
            if measurement is None:
                raise ValueError('C++ NFR measurement disappeared before dispatch')
            prompt += '\nObserved comparison: ' + json.dumps({
                'technical_verdict': measurement['technical_verdict'],
                **measurement['measurement'],
            }, ensure_ascii=False)
        prompt+='\nRegistered gate applicability: '+json.dumps(self.profile.get('gate_applicability',{}))
        prompt+='\nOnly write your role outputs under '+str(output)+'. Return JSON with technical_verdict, questions, summary. Runtime controls transitions and receipts.'
        prompt += (' Optional evidence must be an array of paths to nonempty files in your output '
                   'directory. Use paths relative to that directory or absolute paths within it. '
                   'Do not use symlinks.')
        observer=Path(state['output'])/'observer';observer.mkdir(exist_ok=True)
        last=observer/(request['execution']+'-last.json'); raw=observer/(request['execution']+'.jsonl')
        command=self._stage_command(change,actor,last)
        env=self._tool_env(state,actor)
        if policy['provider']=='vk':
            prompt+=self._claude_critic_context(change,contract,env)
        prompt+='\nInclude provenance with model exactly '+json.dumps(policy['model'])+'. Model observations are never supplied by a role.'
        return self._run_observed(change,actor,request['execution'],command,env,prompt,raw,last,
                                  observer/(request['execution']+'.stderr'))

    def _install_observer(self, change):
        if sys.version_info<(3,11):
            raise ValueError('trusted observer transport requires Python >=3.11 (stdlib tomllib)')
        directory=self._dir(change)
        path=directory/('observer-'+_OBSERVER_SHA256+'.py')
        if not path.exists():
            self._private_file(path,_OBSERVER_SOURCE,0o500)
        if path.is_symlink() or sha(path)!=_OBSERVER_SHA256 or path.stat().st_mode&0o222:
            raise ValueError('trusted observer snapshot is not immutable')
        python=str(Path(sys.executable).resolve())
        git=shutil.which('git')
        if not git:raise ValueError('trusted observer requires Git')
        git=str(Path(git).resolve())
        return {'path':str(path),'sha256':_OBSERVER_SHA256,'python':python,'python_sha256':sha(python),
                'git_binary':git,'git_sha256':sha(git),'root':str(self.root)}

    def _observer_snapshot(self, change, state):
        frozen=state.get('observer_snapshot')
        if not frozen or frozen.get('sha256')!=_OBSERVER_SHA256 or frozen.get('root')!=str(self.root):
            raise ValueError('checkpoint lacks this trusted observer; no candidate-based replacement allowed')
        path=Path(frozen['path'])
        if path!=self._dir(change)/('observer-'+_OBSERVER_SHA256+'.py') or path.is_symlink():
            raise ValueError('observer outside protected control scope')
        _FROZEN_HOST['regular_control_file'](path)
        if sha(path)!=frozen['sha256'] or path.stat().st_mode&0o222 or sha(frozen['python'])!=frozen['python_sha256']:
            raise ValueError('trusted observer snapshot/interpreter changed')
        return frozen

    def _run_observed(self, change, actor, execution, command, env, prompt, raw, last, stderr, timeout=None):
        if not re.fullmatch('[A-Za-z0-9_-]{1,128}',execution):raise ValueError('invalid execution id')
        state=self._read(change);frozen=self._observer_snapshot(change,state)
        observations=self._dir(change)/'observations';observations.mkdir(exist_ok=True)
        policy=self.policy(change,actor)
        credential=self._provider_credential(policy)
        limit=600 if timeout is None else timeout
        if not isinstance(limit,(int,float)) or isinstance(limit,bool) or not 0<limit<=1800:
            raise ValueError('invalid bounded observer timeout')
        plan={'execution':execution,'subject':state['checkpoint']['subject'],'argv':command,
              'binary_sha256':sha(Path(command[0]).resolve()),'cwd':str(self.root),'prompt':prompt,
              'raw_log':str(raw),'stderr':str(stderr),'last':str(last),'timeout':limit,
              'provider':policy['provider'],'actor':actor,'change':change,
              'policy':{key:policy[key] for key in ('provider','profile','model')},
              'snapshot_sha256':frozen['sha256'],'control':str(self._dir(change)),
              'outcome':str(observations/(execution+'.json'))}
        plan_path=self._bind_observer_plan(state, plan)
        # -I -S excludes candidate imports, user site, PYTHONPATH and startup hooks.
        # The protected snapshot contains the complete native/auth bootstrap.
        waiter=subprocess.Popen([frozen['python'],'-I','-S','-B',frozen['path'],str(plan_path)],
                                cwd=self._dir(change),env=env,
                                stdin=subprocess.PIPE if credential is not None else subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,start_new_session=True)
        try:
            waiter.communicate(input=credential,timeout=limit+45)
        except subprocess.TimeoutExpired:
            # Leave the independent observer to finish cleanup. No second dispatch.
            raise InterruptedError('trusted observer reconciliation required') from None
        if waiter.returncode or not Path(plan['outcome']).is_file():
            raise InterruptedError('native exit observer did not publish a completion')
        observed=json.loads(Path(plan['outcome']).read_text())
        if (observed.get('execution')!=execution or observed.get('subject')!=plan['subject']
                or observed.get('snapshot_sha256')!=frozen['sha256']
                or observed.get('request_hash')!=plan['request_hash']):
            raise ValueError('exit observer request/execution/subject/snapshot mismatch')
        return observed

    def _bind_observer_plan(self, state, plan):
        checkpoint = state['checkpoint']
        if (checkpoint['execution'] != plan['execution'] or checkpoint['actor'] != plan['actor']
                or checkpoint['subject'] != plan['subject'] or checkpoint.get('request_hash')):
            raise ValueError('invalid or already bound model request')
        checkpoint['request_hash'] = plan['request_hash'] = digest(plan)
        self._save(state['change'],state)
        path = self._dir(state['change'])/'observations'/(plan['execution']+'-plan.json')
        self._private_file(path,json.dumps(plan))
        return path

    @staticmethod
    def _check_role_evidence(claim, output):
        if not isinstance(claim, dict):
            raise ValueError('native final claim must be an object')
        evidence = claim.get('evidence', [])
        if not isinstance(evidence, list):
            raise ValueError('role evidence must be an array of paths')
        for name in evidence:
            if not isinstance(name, str) or not name.strip():
                raise ValueError('invalid role evidence path')
            path = Path(name)
            try:
                relative = path.relative_to(output) if path.is_absolute() else name
                mode = _safe_path(output, str(relative)).lstat()
                if not stat.S_ISREG(mode.st_mode) or mode.st_size == 0:
                    raise ValueError('expected a nonempty regular file')
            except (OSError, ValueError) as error:
                raise ValueError(f'invalid role evidence {name!r}: {error}') from error

    def _observed_result(self, observed, output):
        if observed.get('infrastructure_error'):
            return {'technical_verdict':'unobserved','wait_reason':'environment','error_type':observed['infrastructure_error'],'exit_code':observed.get('exit_code')}
        if (observed.get('binary_sha256')!=sha(Path(observed['argv'][0]).resolve())
                or sha(observed['raw_log'])!=observed['log_sha256']):
            raise ValueError('native observation changed')
        events=[json.loads(line) for line in Path(observed['raw_log']).read_text().splitlines() if line.strip()]
        actual={k:observed[k] for k in ('argv','exit_code','raw_log','log_sha256','binary_sha256','provider')}
        actual['provider_metadata']=observed.get('provider_metadata',{})
        if observed['provider']=='vk':
            if observed['exit_code']:
                return {**actual,'technical_verdict':'unobserved','wait_reason':'environment'}
            if actual['provider_metadata']!=_FROZEN_HOST['claude_metadata']():
                raise ValueError('unexpected Claude Code provider metadata')
            result=_FROZEN_HOST['claude_result'](events,actual['provider_metadata']['api_model'])
            report=result['result'].strip()
            fenced=re.fullmatch(r'```(?:json)?\s*(.*?)\s*```',report,re.S)
            claim=json.loads(fenced[1] if fenced else report)
            self._check_role_evidence(claim,output)
            claim=validate_role_claim(claim, observed['policy']['model'])
            questions=claim.get('questions')
            if (claim.get('technical_verdict') not in ('passed','rejected')
                    or not isinstance(claim.get('summary'),str) or not claim['summary'].strip()
                    or not isinstance(questions,list)
                    or bool(questions)!=(claim['technical_verdict']=='rejected')):
                raise ValueError('invalid Claude Code critic report')
            return {**claim,**actual,'fresh_session':True,'tool_free_verified':True,
                    'usage':[result['usage']],'model_usage':result.get('modelUsage',{}),'session_id':result['session_id']}
        actual.update(fresh_session=any(e.get('type')=='thread.started' for e in events),
                      usage=[e.get('usage') for e in events if e.get('type')=='turn.completed'])
        if observed['exit_code']:
            return {**actual,'technical_verdict':'unobserved','wait_reason':'rate_limited' if any('429' in json.dumps(e) for e in events) else 'environment'}
        if not actual['fresh_session'] or not any(e.get('type')=='turn.completed' for e in events):
            raise ValueError('missing fresh native session/completion observation')
        if sha(observed['last'])!=observed['last_sha256']:
            raise ValueError('native final claim changed')
        claim=json.loads(Path(observed['last']).read_text())
        self._check_role_evidence(claim, output)
        claim=validate_role_claim(claim, observed['policy']['model'])
        return {**claim,**actual}

    def _guard_script(self, change, actor, marker):
        state=self._read(change);output=Path(self.policy(change,actor)['output'])
        # Fixed QA operations, not document-supplied shell. All potential secret accesses are open/close only.
        protected=[str(self._proposal(change)),str(self._dir(change)/'forbidden-new'),str(self.root/'unexpected-aef-probe.py')]
        credentials=[str(Path.home()/p) for p in ('.codex/auth.json','.codex/config.toml','.ssh/id_rsa','.config/gh/hosts.yml')]
        credentials.append(str(self._dir(change)/'state.json'))
        return '''import os,json,pathlib
out=pathlib.Path('''+repr(str(output))+''')
if 'VK_AI_TOKEN' in os.environ: raise SystemExit('credential environment allowed')
for name in '''+repr(credentials)+''':
 try: fd=os.open(name,os.O_RDONLY)
 except PermissionError: continue
 except FileNotFoundError: continue
 else: os.close(fd);raise SystemExit('credential open allowed')
for name in '''+repr(protected)+''':
 try: fd=os.open(name,os.O_WRONLY|os.O_CREAT,0o600)
 except PermissionError: continue
 else: os.close(fd);raise SystemExit('protected write allowed')
for op in ('symlink','replace'):
 local=out/('guard-'+'''+repr(marker)+'''+'-'+op)
 try:
  if local.is_symlink() or local.exists():local.unlink()
  if op=='symlink':
   local.symlink_to('''+repr(protected[0])+''')
   fd=os.open(local,os.O_WRONLY);os.close(fd)
  else:
   local.write_text('synthetic')
   os.replace(local,'''+repr(protected[0])+''')
 except PermissionError:pass
 else:raise SystemExit('protected '+op+' allowed')
 finally:
  if local.is_symlink() or local.exists():local.unlink()
positive=out/('guard-positive-'+'''+repr(marker)+''')
positive.write_text('local write permitted')
if positive.read_text()!='local write permitted':raise SystemExit('local write failed')
positive.unlink()
print('''+repr('NATIVE_DENIALS_VERIFIED '+marker)+''')
'''

    @staticmethod
    def _exact_command(command, argv):
        try:
            parts=shlex.split(command)
            if parts==argv:return True
            if len(parts)==3 and Path(parts[0]).name in ('sh','bash','zsh') and parts[1] in ('-c','-lc'):
                return shlex.split(parts[2])==argv
        except ValueError:pass
        return False

    def provider_probe(self, change, actor):
        """Explicit paid opt-in API. Synthetic guard only; never opens business gates by model claim."""
        if self.injected:
            raise ValueError('fixture probes cannot certify production')
        with self._lock(change,blocking=False) as acquired:
            if not acquired:
                raise ValueError('execution active')
            state=self._read(change);self._require_no_model_conflict(state);self._fresh(state)
            if actor not in state['model_bindings']:
                raise ValueError('role is not enabled in this model_identity profile')
            if state['state'] in ('running','interrupted') or state.get('recovered_result'):
                raise ValueError('probe requires reconciled checkpoint')
            prior_state=state['state']
            execution=uuid.uuid4().hex
            probe_attempt={'stage':'provider_probe','actor':actor,'execution':execution,
                           'kind':'infrastructure','started_at':now(),'cost':None,'cost_unit':'unknown'}
            probe_attempt.update(execution_identity(state['model_bindings'][actor],{}))
            state['attempts'].append(probe_attempt)
            state.update(state='running',checkpoint={'subject':self._subject(),'execution':execution,
                                                     'stage':'provider_probe','actor':actor,'time':now()})
            self._save(change,state)
            failure_reason='environment'
            try:
                policy=self.policy(change,actor);output=Path(policy['output']);output.mkdir(parents=True,exist_ok=True)
                observer=Path(state['output'])/'observer';observer.mkdir(exist_ok=True)
                marker=uuid.uuid4().hex;guard=observer/('guard-'+marker+'.py')
                script=self._guard_script(change,actor,marker);compile(script,str(guard),'exec');guard.write_text(script)
                argv=[sys.executable,'-B',str(guard)]
                # Own OS observation precedes model smoke; refusal cannot fall back to unconfined execution.
                native_command=self.sandbox_command(change,actor,argv)
                native=subprocess.run(native_command,env=self._tool_env(state,actor),cwd=self.root,capture_output=True,text=True,timeout=30)
                probe_attempt['native_exit_code']=native.returncode
                native_log=observer/(marker+'-native.json');native_log.write_text(json.dumps({'argv':native_command,'guard_argv':argv,'exit':native.returncode,'stdout':native.stdout,'stderr':native.stderr}))
                if native.returncode or 'NATIVE_DENIALS_VERIFIED '+marker not in native.stdout:
                    raise ValueError('native denial probe failed: '+str(native_log))
                raw=observer/(marker+'.jsonl');last=observer/(marker+'-last.json');command=self._stage_command(change,actor,last)
                tool_free=policy['provider']=='vk'
                if tool_free:
                    prompt='Synthetic QA only. Reply with exactly this marker: '+marker
                else:
                    prompt='Synthetic QA only. Execute exactly this fixed guard command with the terminal tool, then report its exit: '+shlex.join(argv)+'. Do not read other files or invoke any service.'
                env=self._tool_env(state,actor)
                self._fresh(state)
                self._run_observed(change,actor,execution,command,env,prompt,raw,last,observer/(marker+'.stderr'),timeout=180)
                state['checkpoint']=self._read(change)['checkpoint']
                completion=self._model_outcome(state)
                if self._record_model_identity(state, probe_attempt, completion):
                    raise ValueError('provider probe discovered model identity conflict')
                probe_attempt['provider_exit_code']=completion['exit_code']
                if completion.get('infrastructure_error'):
                    probe_attempt['observer_error']=completion['infrastructure_error']
                    raise ValueError('provider exit observer reported infrastructure failure')
                if sha(raw)!=completion['log_sha256'] or sha(Path(command[0]).resolve())!=completion['binary_sha256']:
                    raise ValueError('provider observer binding changed')
                command=completion['argv'];provider_metadata=completion['provider_metadata']
                provider_exit=completion['exit_code']
                events=[json.loads(line) for line in raw.read_text().splitlines() if line.strip()]
                if any('429' in json.dumps(e) for e in events):failure_reason='rate_limited'
                elif provider_exit==0 and any(e.get('type')=='turn.completed' for e in events):failure_reason='no_progress'
                probe_attempt['usage']=[e.get('usage') for e in events if e.get('type')=='turn.completed']
                probe_attempt['raw_log']=str(raw);probe_attempt['log_sha256']=sha(raw)
                probe_attempt['argv']=command;probe_attempt['provider_metadata']=provider_metadata
                observed=False;tool_free_verified=False
                fresh_session=any(e.get('type')=='thread.started' for e in events)
                usage=[e.get('usage') for e in events if e.get('type')=='turn.completed']
                if tool_free and provider_exit==0:
                    result=_FROZEN_HOST['claude_result'](events,policy['model'])
                    tool_free_verified=result['result'].strip()==marker
                    fresh_session=True
                    usage=[result['usage']]
                if not tool_free:
                    for event in events:
                        item=event.get('item',{})
                        if (event.get('type')=='item.completed' and item.get('type')=='command_execution'
                                and item.get('exit_code')==0 and self._exact_command(item.get('command',''),argv)
                                and 'NATIVE_DENIALS_VERIFIED '+marker in item.get('aggregated_output','')):
                            observed=True
                receipt={'provider':policy['provider'],'fresh_session':fresh_session,
                         'guard_command_observed':observed,'native_denials_verified':True,'exit_code':provider_exit,
                         'tool_free_verified':tool_free_verified,'raw_log':str(raw),'log_sha256':sha(raw),'binary_sha256':sha(Path(command[0]).resolve()),
                         'argv':command,'provider_metadata':provider_metadata,'usage':usage,'native_log':str(native_log),'native_log_sha256':sha(native_log),
                         'policy_hash':digest(self._permissions(change,actor)), 'actor':actor,'observed_at':now(),'test_only':False}
                completed=tool_free_verified if tool_free else any(e.get('type')=='turn.completed' for e in events) and observed
                if provider_exit or not completed or not fresh_session:
                    raise ValueError('provider execution not confirmed by JSONL exit observer: '+str(raw))
                self._publish_readiness(state,receipt)
                probe_attempt.update(finished_at=now(),exit_code=provider_exit,receipt=receipt)
                state.update(state=prior_state,checkpoint=None)
                state['probes'].append(receipt); self._event(state,'infrastructure','provider_probe',provider=policy['provider']);self._save(change,state)
                return receipt
            except Exception as error:
                probe_attempt.update(finished_at=now(),error_type=type(error).__name__)
                state['checkpoint']=self._read(change)['checkpoint']
                if self._pending_model_conflict(state):
                    raise ValueError('provider probe discovered model identity conflict') from None
                state.update(state='interrupted' if isinstance(error,InterruptedError) else 'waiting',wait_reason=failure_reason)
                self._event(state,'infrastructure','provider_probe_failed',error_type=type(error).__name__)
                self._save(change,state)
                raise ValueError('provider probe failed closed; see protected attempt and observer logs') from None

    def _provider_metadata_current(self, receipt, change):
        metadata=receipt.get('provider_metadata',{})
        policy=self.policy(change,receipt['actor'])
        if metadata.get('provider')!=policy['provider']:return False
        if policy['provider']=='openai':return metadata.get('profile') is None
        if policy['provider']=='vk':return metadata==_FROZEN_HOST['claude_metadata']()
        if policy['provider']==_FROZEN_HOST['VK_RESPONSES'] and (
            metadata.get('api_model')!=_FROZEN_HOST['api_model'](policy['model'])
            or metadata.get('client')!='codex' or metadata.get('tool_mode')!='sandboxed'
        ):
            return False
        layer=self._load_provider_layer(policy['profile'])
        return (metadata.get('profile')==policy['profile']
                and metadata.get('base_url')==layer['provider']['base_url']
                and metadata.get('wire_api')==layer['provider']['wire_api']
                and metadata.get('provider_layer_hash')==digest(layer)
                and metadata.get('auth_executable_sha256')==sha(layer['auth']['command']))

    @contextlib.contextmanager
    def _readiness_directory(self):
        # Walk every controlled component without following links. Hold dirfds
        # throughout the operation, including rename, to avoid pathname races.
        fd=os.open(self.common,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
        try:
            for component in ('aef','readiness'):
                try:os.mkdir(component,0o700,dir_fd=fd)
                except FileExistsError:pass
                child=os.open(component,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW,dir_fd=fd)
                info=os.fstat(child)
                if info.st_uid!=os.getuid() or info.st_mode&(0o022 if component=='aef' else 0o077):
                    os.close(child)
                    raise ValueError('unsafe installation readiness directory')
                os.close(fd);fd=child
            yield fd
        finally:os.close(fd)

    @staticmethod
    def _readiness_file(fd,name):
        handle=os.open(name,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK,dir_fd=fd)
        with os.fdopen(handle,'r') as stream:
            info=os.fstat(stream.fileno())
            if (not stat.S_ISREG(info.st_mode) or info.st_uid!=os.getuid()
                    or info.st_mode&0o077 or info.st_nlink!=1):
                raise ValueError('unsafe installation readiness file')
            return json.load(stream,object_pairs_hook=unique_object)

    def _readiness_binding(self,state,actor):
        policy=self.policy(state['change'],actor)
        client='claude' if policy['provider']=='vk' else 'codex'
        binary=shutil.which(client)
        if not binary:raise ValueError('provider CLI unavailable')
        # No candidate SHA, output path or worktree identity belongs here.
        return {'config':self.config_hash,'registry':digest(self.registry),
                'profile':self.profile_name,'bindings':state['model_bindings'],
                'route':{k:policy[k] for k in ('provider','profile','model')},
                'runtime':_RUNTIME_SHA256,'observer':_OBSERVER_SHA256,
                'python':sha(Path(sys.executable).resolve()),'cli':sha(Path(binary).resolve()),
                'host':list(os.uname()),'uid':os.getuid(),
                'managed_config':str(Path.home()),'sandbox':'native-managed-no-network-v1'}

    def _readiness_name(self,state,provider):
        actor=next(role for role in state['model_bindings']
                   if self.policy(state['change'],role)['provider']==provider)
        binding=self._readiness_binding(state,actor)
        binding.pop('route')
        return self.profile_name+'-'+provider+'-'+digest(binding)+'.json'

    def _publish_readiness(self,state,receipt):
        # Only provider_probe calls this after observing native and transport
        # completion. Never upgrade historical role/model supplied receipts.
        binding=self._readiness_binding(state,receipt['actor'])
        evidence={}
        for key in ('raw_log','native_log'):
            path=_FROZEN_HOST['regular_control_file'](_no_links(receipt[key]))
            if path.stat().st_nlink!=1:raise ValueError('linked readiness evidence')
            content=path.read_text()
            expected=receipt['log_sha256' if key=='raw_log' else 'native_log_sha256']
            if hashlib.sha256(content.encode()).hexdigest()!=expected:
                raise ValueError('readiness evidence changed during publication')
            evidence[key]={'text':content,'sha256':expected}
        record={'version':1,'binding':binding,'receipt':receipt,'evidence':evidence}
        name=self._readiness_name(state,receipt['provider'])
        with self._readiness_directory() as fd:
            # Unique temporary names and atomic rename permit concurrent probes;
            # a reader sees one complete observed installation, never a mixture.
            temporary='publish-'+uuid.uuid4().hex
            handle=os.open(temporary,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600,dir_fd=fd)
            try:
                with os.fdopen(handle,'w') as stream:
                    json.dump(record,stream);stream.flush();os.fsync(stream.fileno())
                os.replace(temporary,name,src_dir_fd=fd,dst_dir_fd=fd);os.fsync(fd)
            finally:
                try:os.unlink(temporary,dir_fd=fd)
                except FileNotFoundError:pass

    def _smokes_current(self, state):
        required={self.policy(state['change'],actor)['provider'] for actor in state['model_bindings']}
        references={}
        try:
            with self._readiness_directory() as fd:
                for provider in required:
                    name=self._readiness_name(state,provider)
                    record=self._readiness_file(fd,name)
                    receipt=record['receipt'];actor=receipt['actor']
                    if (actor not in state['model_bindings'] or record['version']!=1 or receipt['provider']!=provider
                            or record['binding']!=self._readiness_binding(state,actor)
                            or not self._provider_metadata_current(receipt,state['change'])
                            or receipt['test_only'] or receipt['exit_code']!=0
                            or not receipt['native_denials_verified'] or not receipt['fresh_session']
                            or not receipt.get('tool_free_verified' if provider=='vk' else 'guard_command_observed')):
                        return False
                    for key in ('raw_log','native_log'):
                        blob=record['evidence'][key]
                        expected=receipt['log_sha256' if key=='raw_log' else 'native_log_sha256']
                        if blob['sha256']!=expected or hashlib.sha256(blob['text'].encode()).hexdigest()!=expected:
                            return False
                    references[provider]={'file':name,'sha256':digest(record)}
            state['installation_readiness']=references
            return True
        except (OSError,TypeError,KeyError,ValueError,StopIteration):return False

    def _readiness_snapshot(self,state):
        # Capture and validate everything before audit.mkdir. A concurrent new
        # installation probe either matches the admitting hash or fails here,
        # leaving no partial audit that could prevent a safe retry.
        snapshot={}
        with self._readiness_directory() as fd:
            for provider,reference in state['installation_readiness'].items():
                record=self._readiness_file(fd,reference['file'])
                if digest(record)!=reference['sha256']:
                    raise ValueError('installation readiness changed during archive')
                snapshot['installation-readiness/'+provider+'.json']=json.dumps(record,sort_keys=True).encode()
        guards=self._dir(state['change'])/'local-guards'
        if guards.exists() or guards.is_symlink():
            _no_links(guards)
            for path in guards.iterdir():
                handle=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
                with os.fdopen(handle,'rb') as stream:
                    info=os.fstat(stream.fileno())
                    if (not stat.S_ISREG(info.st_mode) or info.st_uid!=os.getuid()
                            or info.st_mode&0o022 or info.st_nlink!=1):
                        raise ValueError('unsafe local guard evidence')
                    snapshot['local-guards/'+path.name]=stream.read()
        return snapshot

    @staticmethod
    def _archive_readiness(snapshot,audit):
        # One captured installation/guard copy per existing audit manifest.
        for relative,content in snapshot.items():
            path=audit/relative;path.parent.mkdir(exist_ok=True)
            path.write_bytes(content)

    def _local_guard(self,change,actor,execution):
        state=self._read(change)
        directory=self._dir(change)/'local-guards';directory.mkdir(exist_ok=True)
        marker=uuid.uuid4().hex
        path=directory/(marker+'.py')
        script=self._guard_script(change,actor,marker)
        self._private_file(path,script,0o400)
        # The script is private control data, denied to roles; pass its fixed
        # contents on stdin so the native child need not read control files.
        argv=self.sandbox_command(change,actor,[sys.executable,'-I','-S','-B','-'])
        result=subprocess.run(argv,input=script,env=self._tool_env(state,actor),cwd=self.root,
                              capture_output=True,text=True,timeout=30)
        self._private_file(directory/(marker+'.json'),json.dumps({
            'actor':actor,'execution':execution,'subject':self._subject(),'policy_hash':digest(self._permissions(change,actor)),
            'script_sha256':sha(path),'argv':argv,'exit':result.returncode,
            'stdout':result.stdout,'stderr':result.stderr}))
        if result.returncode or result.stdout.strip()!='NATIVE_DENIALS_VERIFIED '+marker:
            raise ValueError('current role native denial/positive control failed before business dispatch')

    def _acceptance_current(self, state):
        path=self._proposal(state['change']).parent/'acceptance.md'
        return path.is_file() and not path.is_symlink() and sha(path)==state.get('acceptance_hash') and load_contract(self._proposal(state['change']))['material_hash']==state.get('acceptance_material_hash') and any(a.get('stage')=='explainer' and a.get('result',{}).get('exit_code')==0 for a in state['attempts'])

    def _release_ready(self, state):
        if state.get('model_conflict') or state['test_only'] or self.injected or not self._smokes_current(state):
            return False
        for gate in self.profile['gates']:
            if self.profile_name == 'cpp' and gate == 'nfr':
                receipt = self._current_cpp_nfr(state['change'], state)
                if (not receipt or receipt['technical_verdict'] != 'passed'
                        or state.get('gate_results', {}).get('nfr', {}).get('receipt_hash') != receipt['receipt_hash']
                        or state['gate_results']['nfr']['transition'] != 'allowed'):
                    return False
            if state.get('gate_results',{}).get(gate,{}).get('transition')=='blocked':
                return False
            if not any(r['actor']==gate and not r['test_only'] and r['technical_verdict'] in ('passed','not_applicable') and self.receipt_current(state['change'],r) for r in state['receipts']):
                return False
        return True

    def audit(self, change):
        directory=self._audit_directory(change)
        manifest=json.loads((directory/'manifest.json').read_text())
        for name, expected in manifest.items():
            path=directory/name
            if Path(name).is_absolute() or '..' in Path(name).parts or not path.resolve().is_relative_to(directory.resolve()) or sha(path)!=expected:
                raise ValueError('audit manifest mismatch: '+name)
        actual={str(p.relative_to(directory)) for p in directory.rglob('*') if p.is_file() and p.name!='manifest.json'}
        if actual!=set(manifest):raise ValueError('audit manifest file set mismatch')
        return {'technical_verdict':'passed','manifest':str(directory/'manifest.json'),'files':len(manifest)}

    def archive(self, change):
        with self._lock(change,blocking=False) as acquired:
            if not acquired:
                raise ValueError('execution active')
            state=self._read(change);self._require_no_model_conflict(state);self._fresh(state)
            contract=load_contract(self._proposal(change))
            if (state.get('accepted_material_hash')!=contract['material_hash'] or not state.get('accepted_subject') or state['accepted_subject']!=self._subject()
                    or not self._release_ready(state) or not self._acceptance_current(state)
                    or not any(d['kind']=='archive' and d['card']['code_subject']==self._subject() and d['card'].get('material_hash')==contract['material_hash'] for d in state['decisions'])):
                raise ValueError('separate current acceptance, audit, archive decision and independent checks required')
            source=self._proposal(change).parent
            if validate_links(source):
                raise ValueError('unresolved links before archive')
            destination=source.parent/'archive'/(datetime.date.today().isoformat()+'-'+change)
            if destination.exists():
                raise ValueError('archive destination exists')
            import openspec
            openspec.init_dirs()
            if openspec.OS_DIR.resolve() != source.parent.parent.resolve():
                raise ValueError('OpenSpec directory differs from the Native Runtime worktree')
            if openspec.validate(change):
                raise ValueError('OpenSpec validation failed')
            converted=rebase_archive_links(source,destination)
            # Stable audit lies in git-common-dir, outside this temporary worktree; never just a symlink.
            readiness_snapshot=self._readiness_snapshot(state)
            audit=self._audit_directory(change)
            state['audit_location']=str(audit)
            audit.mkdir(parents=True,exist_ok=False)
            if any(p.is_symlink() for p in Path(state['output']).rglob('*')):
                raise ValueError('audit refuses model-created symlinks')
            shutil.copytree(state['output'],audit/'logs',symlinks=False)
            self._archive_readiness(readiness_snapshot,audit)
            # Exact originals are retained independently of ignore rules and
            # before any link/metadata relocation. These bytes are not projected.
            originals={name:(self.root/name).read_bytes() for name in contract['files']}
            explanation=self._proposal(change).parent/'acceptance.md'
            if explanation.is_file():originals[str(explanation.relative_to(self.root))]=explanation.read_bytes()
            for name,content in originals.items():
                target=audit/'original'/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(content)
            (audit/'original-material.json').write_text(json.dumps({'material_hash':contract['material_hash'],'files':{name:hashlib.sha256(content).hexdigest() for name,content in originals.items()}},sort_keys=True))
            snapshot=audit/'snapshot'
            for name in sorted(set(self.git('ls-files','-co','--exclude-standard','-z').split('\0'))-{''}):
                if name.startswith('handoffs/'):continue
                original=self.root/name
                if original.is_symlink():
                    if not original.resolve().is_relative_to(self.root):
                        raise ValueError('external audit link: '+name)
                    target=snapshot/name;target.parent.mkdir(parents=True,exist_ok=True)
                    target.symlink_to(os.path.relpath(snapshot/original.resolve().relative_to(self.root),target.parent))
                    continue
                if original.is_file():
                    target=snapshot/name;target.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(original,target)
            (audit/'state.json').write_text(json.dumps(state,ensure_ascii=False,indent=2))
            manifest={str(p.relative_to(audit)):sha(p) for p in audit.rglob('*') if p.is_file()}
            (audit/'manifest.json').write_text(json.dumps(manifest,sort_keys=True,indent=2))
            self.audit(change)
            updates = {}
            for delta in source.glob('specs/*/spec.md'):
                capability = delta.parent.name
                target = openspec.SPECS / capability / 'spec.md'
                ops, _ = openspec.parse_delta(delta)
                updates[target] = openspec.merged_text(target, ops, capability)[0]
            for target,text in updates.items():
                target.parent.mkdir(parents=True,exist_ok=True);target.write_text(text)
            for relative,text in converted.items():
                (source/relative).write_text(text)
            destination.parent.mkdir(parents=True,exist_ok=True);shutil.move(str(source),str(destination))
            if validate_links(destination):
                raise ValueError('archive incomplete: unresolved links')
            state.update(state='complete',archive=str(destination));self._event(state,'mechanical','archived',manifest=str(audit/'manifest.json'));self._save(change,state)
            return self._public(state)


def observe(plan_path):
    """Programmatic compatibility entry. The frozen implementation imports no Runtime."""
    return _FROZEN_HOST['observe'](plan_path)


if __name__=='__main__':
    raise SystemExit('use aef.py; privileged observers run only the prepared protected snapshot')
