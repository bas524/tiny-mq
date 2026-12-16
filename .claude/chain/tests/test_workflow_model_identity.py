"""MI-1 through MI-5 use local fixtures and never contact a provider."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

from test_workflow_contract import WorkflowFixture
from workflow_model_identity import bind_models, execution_identity, unique_object
from workflow_runtime import Runtime, sha

CHANGE = '79-demo'


def install_fixture_identity(fixture):
    """Only the temporary fixture gets alternatives to colliding role assignments."""
    chain = fixture.root / '.claude/chain'
    env = chain / 'chain.env'
    config = env.read_text().replace('MODEL_CONFORMANCE=gpt-6.1-sol', 'MODEL_CONFORMANCE=gpt-fixture-conformance')
    config = config.replace('MODEL_DOCWRITER=gpt-6.1-sol', 'MODEL_DOCWRITER=gpt-fixture-docwriter')
    env.write_text(config)
    registry = chain / 'workflow-checks.json'
    data = json.loads(registry.read_text())
    identity = json.loads((Path(__file__).resolve().parents[1] / registry.name).read_text())['model_identity']
    identity['bindings'].update({
        'gpt-fixture-conformance': {'id':'gpt-fixture-conformance', 'family':'gpt-fixture'},
        'gpt-fixture-docwriter': {'id':'gpt-fixture-docwriter', 'family':'gpt-fixture'},
    })
    data['model_identity'] = identity
    registry.write_text(json.dumps(data))
    fixture.git('add', '.claude/chain/chain.env', '.claude/chain/workflow-checks.json')
    fixture.git('commit', '-qm', 'pin independent fixture models')


def observed_fixture(runtime, change, actor, execution, command, prompt, raw, last, stderr,
                     claim, *, observation=None, exit_code=0):
    """Stand in only for the trusted adapter, using its real protected plan binding."""
    state = runtime._read(change)
    control = runtime._dir(change)
    path = control/'observations'/(execution+'.json')
    path.parent.mkdir(exist_ok=True)
    policy = runtime.policy(change, actor)
    plan = {'execution':execution, 'subject':state['checkpoint']['subject'], 'argv':command,
            'binary_sha256':sha(Path(command[0]).resolve()), 'cwd':str(runtime.root), 'prompt':prompt,
            'raw_log':str(raw), 'stderr':str(stderr), 'last':str(last), 'timeout':60,
            'provider':policy['provider'], 'actor':actor, 'change':change,
            'policy':{key:policy[key] for key in ('provider','profile','model')},
            'snapshot_sha256':state['observer_snapshot']['sha256'], 'control':str(control), 'outcome':str(path)}
    runtime._bind_observer_plan(state, plan)
    raw.write_text('{"type":"thread.started"}\n{"type":"turn.completed"}\n')
    last.write_text(json.dumps(claim) if isinstance(claim,dict) else claim)
    result = {key:value for key,value in plan.items() if key!='prompt'}
    result.update(exit_code=exit_code, completed_at='fixture', after_subject=runtime._subject(),
                  log_sha256=sha(raw), last_sha256=sha(last))
    if observation is not None:
        result['model_observation']=observation
    runtime._private_file(path,json.dumps(result))
    return result


class ModelRegistryTest(unittest.TestCase):
    def test_installed_flash_alias_keeps_canonical_model_and_provider_independence(self):
        root=Path(__file__).resolve().parents[3]
        for profile in ('harness','cpp'):
            bindings=Runtime(root,profile=profile).model_check()['bindings']
            self.assertEqual(bindings['producer']['model'],'gpt-6.1-sol')
            self.assertEqual(bindings['reviewer']['model'],'deepseek-v4-pro')
            for role in ('conformance','docwriter'):
                self.assertEqual(bindings[role]['model'],'claude-deepseek-flash')
                self.assertEqual(bindings[role]['id'],bindings['explainer']['id'])
                self.assertEqual(bindings[role]['family'],bindings['explainer']['family'])
        runtime=Runtime(root)
        policy=runtime.registry['model_identity']
        with self.assertRaisesRegex(ValueError,'producer and conformance use the same model'):
            bind_models(policy,{'producer':'deepseek-flash','conformance':'claude-deepseek-flash'},
                        ('producer','conformance'))

    def test_aliases_families_disabled_roles_and_invalid_registry(self):
        roles = ('producer','reviewer','critic','docwriter')
        models = dict(zip(roles, ('p','r','c','d')))
        bindings = {name:{'id':name,'family':name} for name in models.values()}
        policy = {'different_families':True,'bindings':bindings}
        self.assertEqual(set(bind_models(policy,models,roles)),set(roles))
        bindings['r'] = {'id':'p','family':'p'}
        bindings['c'] = {'id':'p','family':'p'}
        with self.assertRaisesRegex(ValueError,'producer and reviewer.*producer and critic.*same family'):
            bind_models(policy,models,roles)
        bindings['r'] = {'id':'r','family':'p'}
        bindings['c'] = {'id':'c','family':'c'}
        with self.assertRaisesRegex(ValueError,'same family'):
            bind_models(policy,models,roles)
        policy['different_families']=False
        self.assertEqual(bind_models(policy,models,roles)['reviewer']['id'],'r')
        for bad in ('', ' p', 'p\0'):
            with self.subTest(alias=bad):
                malformed=copy.deepcopy(policy)
                malformed['bindings'][bad]={'id':'p','family':'p'}
                with self.assertRaisesRegex(ValueError,'invalid model_identity binding'):
                    bind_models(malformed,models,roles)
        bindings['alias']={'id':'p','family':'wrong'}
        with self.assertRaisesRegex(ValueError,'multiple families'):
            bind_models(policy,models,roles)
        with self.assertRaisesRegex(ValueError,'duplicate'):
            json.loads('{"bindings":{"p":1,"p":2}}',object_pairs_hook=unique_object)

    def test_typed_adapter_level_and_safe_conflicts(self):
        binding={'model':'alias','id':'id-a','family':'family-a'}
        for outcome,expected in (
            ({},'declared'),
            ({'model_observation':{'status':'declared'}},'declared'),
            ({'model_observation':{'status':'observed','id':'id-a'}},'observed'),
            ({'model_observation':{'status':'observed','id':'id-b'}},'conflict'),
            ({'model_observation':{'status':'declared','injected':'private'}},'conflict'),
            ({'model_observation':None},'conflict'),
            ({'model_observation':{'status':'conflict'}},'conflict'),
        ):
            with self.subTest(outcome=outcome):
                evidence=execution_identity(binding,outcome)
                self.assertEqual(evidence['model_identity'],expected)
                self.assertNotIn('private',json.dumps(evidence))


class ModelExecutionTest(unittest.TestCase):
    def setUp(self):
        self.fixture = WorkflowFixture()
        self.addCleanup(self.fixture.close)
        install_fixture_identity(self.fixture)
        agent_dir = self.fixture.root / '.claude/agents'
        agent_dir.mkdir()
        for role in ('spec-critic','producer','reviewer','doc-writer','explainer',
                     'specialist-nfr','specialist-conformance','specialist-security'):
            (agent_dir/(role+'.md')).write_text('Local fixture role.')
        self.fixture.git('add','.claude/agents')
        self.fixture.git('commit','-qm','pin fixture role files')
        self.source={'role':'user','provenance':'user','message_id':'fixture-owner','thread_id':'fixture-thread',
                     'text':'Fixture owner decision'}
        self.runtime=Runtime(self.fixture.root,source_reader=lambda ref:self.source,
                             check_runner=lambda argv,**kwargs:subprocess.run(argv,capture_output=True,text=True,**kwargs))
        self.runtime.prepare(CHANGE)
        self.approve()

    def approve(self):
        card=self.runtime.status(CHANGE)['pending_decision']
        self.runtime.record_decision(CHANGE,{'kind':card['kind'],'subject':card['subject'],'owner':'Owner',
                                            'source':{**self.source,'quote':self.source['text']}})

    def run_with_adapter(self, *, observed=None, malformed=False, wrong_claim=False, lose=False,
                         exit_code=0, change_output=None):
        def observe(change, actor, execution, command, env, prompt, raw, last, stderr):
            policy=self.runtime.policy(change,actor)
            self.assertIn(json.dumps(policy['model']),prompt)
            claim={'technical_verdict':'passed','questions':[],'summary':'Fixture role',
                   'provenance':{'model':'wrong' if wrong_claim else policy['model']},
                   'model_observation':{'status':'observed','id':'role-forgery'}}
            if wrong_claim:
                claim['wait_reason']='environment'
            if change_output and actor=='producer':
                change_output()
            adapter_observation = observed(actor) if callable(observed) else observed
            result=observed_fixture(self.runtime,change,actor,execution,command,prompt,raw,last,stderr,
                                    'Malformed role bytes' if malformed else claim,
                                    observation=adapter_observation,exit_code=exit_code)
            if lose is True or lose==actor:
                raise InterruptedError('fixture lost coordinator')
            return result

        with (patch.object(self.runtime,'_run_observed',side_effect=observe) as launch,
              patch.object(self.runtime,'_smokes_current',return_value=True),
              patch.object(self.runtime, '_local_guard'),
              patch.object(self.runtime,'_codex_command',return_value=[sys.executable])):
            return self.runtime.next(CHANGE),launch.call_count

    def test_declared_role_forgery_does_not_set_level(self):
        state,calls=self.run_with_adapter()
        self.assertEqual(calls,1)
        attempt=state['attempts'][-1]
        self.assertEqual(attempt['model_identity'],'declared')
        self.assertNotIn('model_observation',attempt['result'])
        self.assertEqual(state['pending_decision']['kind'],'architecture')

    def test_conflict_beats_failed_exit_or_invalid_markdown(self):
        state,calls=self.run_with_adapter(observed={'status':'conflict'},malformed=True,exit_code=None)
        self.assertEqual(calls,1)
        self.assertEqual(state['state'],'blocked')
        self.assertEqual(state['attempts'][-1]['model_identity'],'conflict')
        for operation in (self.runtime.resume,self.runtime.verify,self.runtime.archive,self.runtime.provider_probe):
            args=('fixture resume',) if operation==self.runtime.resume else ('reviewer',) if operation==self.runtime.provider_probe else ()
            with self.assertRaisesRegex(ValueError,'model_identity conflict|fixture probes'):
                operation(CHANGE,*args)
        self.assertEqual(self.runtime.next(CHANGE)['dispatches'],1)
        with self.assertRaisesRegex(ValueError,'changed contract or model binding'):
            self.runtime.next(CHANGE,targets=['code.py'])
        self.assertEqual(self.runtime.status(CHANGE)['state'],'blocked')

    def test_recovered_exact_observation_keeps_one_dispatch(self):
        state,calls=self.run_with_adapter(observed={'status':'observed','id':'deepseek-v4-pro'},lose=True)
        self.assertEqual(calls,1)
        self.assertEqual(state['state'],'interrupted')
        self.assertTrue(state['checkpoint']['request_hash'])
        self.assertEqual(self.runtime.resume(CHANGE,'Fixture coordinator reconciled')['state'],'ready')
        state=self.runtime.next(CHANGE)
        self.assertEqual(state['dispatches'],1)
        self.assertEqual(state['attempts'][-1]['model_identity'],'observed')
        self.assertEqual(state['pending_decision']['kind'],'architecture')

    def test_wait_flag_never_bypasses_model_provenance(self):
        state,calls=self.run_with_adapter(wrong_claim=True)
        self.assertEqual(calls,1)
        self.assertIn('provenance.model',state['attempts'][-1]['error'])
        self.assertTrue(state['checkpoint']['request_hash'])
        self.assertNotIn('critic',state['gate_results'])

    def test_outcome_cannot_be_replayed_or_admit_reverted_producer(self):
        self.run_with_adapter()
        self.approve()
        code = self.fixture.root/'code.py'
        old = code.read_text()
        state,calls=self.run_with_adapter(lose='producer', change_output=lambda:code.write_text('value = 2\n'))
        self.assertEqual(calls,1)
        self.assertEqual(state['state'],'interrupted')
        code.write_text(old)
        with self.assertRaisesRegex(ValueError,'output subject'):
            self.runtime.resume(CHANGE,'Fixture rollback after model completed')
        execution=state['checkpoint']['execution']
        outcome=self.runtime._dir(CHANGE)/'observations'/(execution+'.json')
        other=json.loads(outcome.read_text())
        other['request_hash']='0'*64
        outcome.write_text(json.dumps(other))
        with self.assertRaisesRegex(ValueError,'request/subject/snapshot mismatch'):
            self.runtime.resume(CHANGE,'Fixture replay from other request')
        self.assertEqual(self.runtime.status(CHANGE)['dispatches'],2)

    def test_accepted_pair_uses_exact_producer_execution_even_for_same_bytes(self):
        def observe_role(actor):
            state=self.runtime._read(CHANGE)
            return {'status':'observed', 'id':state['model_bindings'][actor]['id']}

        self.run_with_adapter()
        self.approve()
        state,calls=self.run_with_adapter(observed=observe_role)
        self.assertEqual(calls,6)
        self.assertEqual(state['model_pair']['model_identity'],'observed')
        self.assertEqual(state['pending_decision']['kind'],'acceptance')
        pinned=self.runtime._read(CHANGE)
        previous_producer=pinned['gate_results']['producer']['execution']
        pinned.update(stage='producer',state='ready',pending_decision=None)
        self.runtime._save(CHANGE,pinned)
        state,calls=self.run_with_adapter(lose='reviewer')
        self.assertEqual(calls,2)
        self.assertNotEqual(state['gate_results']['producer']['execution'],previous_producer)
        self.assertNotIn('model_pair',state)
        self.runtime.resume(CHANGE,'Recover the newer Reviewer')
        with patch.object(self.runtime,'_smokes_current',return_value=False):
            state=self.runtime.next(CHANGE)
        self.assertEqual(state['model_pair']['model_identity'],'declared')
        self.assertEqual(state['model_pair']['reviewer']['model_identity'],'declared')

    def test_persisted_conflict_blocks_after_interruption_and_restart_keeps_budget(self):
        state,calls=self.run_with_adapter(observed={'status':'conflict'},lose=True,exit_code=7)
        self.assertEqual(calls,1)
        self.assertEqual(self.runtime.status(CHANGE)['state'],'blocked')
        with self.assertRaisesRegex(ValueError,'model_identity conflict'):
            self.runtime.resume(CHANGE,'Observe blocked conflict')
        design=self.fixture.change/'design.md'
        design.write_text(design.read_text().replace('A local runtime.', 'Revised local runtime.'))
        state=self.runtime.next(CHANGE,targets=['code.py'])
        self.assertEqual(state['dispatches'],1)
        self.assertEqual(state['rounds'],2)
        self.assertEqual(state['pending_decision']['kind'],'business')
        self.assertEqual(state['attempts'][0]['model_identity'],'conflict')
        self.assertNotIn('model_pair',state)

    def test_legacy_read_and_current_collisions_hold_before_dispatch(self):
        registry=self.runtime.registry_path
        config=json.loads(registry.read_text())
        config.pop('model_identity')
        registry.write_text(json.dumps(config))
        legacy=Runtime(self.fixture.root,executor=lambda *args:self.fail('unexpected execution'))
        state=legacy._read(CHANGE)
        state.pop('model_identity_hash')
        state.pop('model_bindings')
        legacy._save(CHANGE,state)
        self.assertEqual(legacy.status(CHANGE)['stage'],'critic')
        with self.assertRaisesRegex(ValueError,'add model_identity'):
            legacy.next(CHANGE)
        with self.assertRaisesRegex(ValueError,'add model_identity'):
            legacy.prepare(CHANGE)

    def test_chain_env_edit_after_runtime_load_blocks_before_dispatch(self):
        env=self.runtime.config_path
        env.write_text(env.read_text()+'\n# Concurrent configuration edit\n')
        self.runtime.executor=lambda *args:self.fail('unexpected execution')
        with self.assertRaisesRegex(ValueError,'chain.env changed after Runtime load'):
            self.runtime.next(CHANGE)
        self.assertEqual(self.runtime.status(CHANGE)['dispatches'],0)

    def test_configuration_comment_cannot_reset_model_conflict(self):
        state,_ = self.run_with_adapter(observed={'status':'conflict'})
        self.assertEqual(state['state'],'blocked')
        env=self.runtime.config_path
        env.write_text(env.read_text()+'\n# Documentation-only edit\n')
        runtime=Runtime(self.fixture.root,executor=lambda *args:self.fail('unexpected execution'))
        with self.assertRaisesRegex(ValueError,'changed contract or model binding'):
            runtime.next(CHANGE,targets=['code.py'])
        self.assertEqual(runtime.status(CHANGE)['dispatches'],1)
        env.write_text(env.read_text().replace('MODEL_CRITIC=deepseek-v4-pro','MODEL_CRITIC=deepseek-flash'))
        runtime=Runtime(self.fixture.root,executor=lambda *args:self.fail('unexpected execution'))
        state=runtime.next(CHANGE,targets=['code.py'])
        self.assertEqual(state['pending_decision']['kind'],'business')
        self.assertEqual(state['dispatches'],1)
        self.assertEqual(state['rounds'],2)
        self.assertEqual(state['attempts'][0]['model_identity'],'conflict')


class ModelBudgetTest(unittest.TestCase):
    def test_model_check_and_mechanical_operations_leave_the_five_role_sequence(self):
        fixture=WorkflowFixture()
        self.addCleanup(fixture.close)
        install_fixture_identity(fixture)
        registry=fixture.root/'.claude/chain/workflow-checks.json'
        config=json.loads(registry.read_text())
        config['profiles']['harness']['gates']=['reviewer']
        registry.write_text(json.dumps(config))
        fixture.git('add', str(registry))
        fixture.git('commit', '-qm', 'pin five-role budget fixture')
        source={'role':'user','provenance':'user','message_id':'fixture-owner',
                'thread_id':'fixture-thread','text':'Fixture owner decision'}
        roles=fixture.root/'.claude/agents';roles.mkdir()
        for role in ('spec-critic','producer','reviewer','doc-writer','explainer'):
            (roles/(role+'.md')).write_text('Fixture role instructions')
        fixture.git('add','.claude/agents');fixture.git('commit','-qm','fixture role instructions')
        calls=[]
        runtime=Runtime(fixture.root,source_reader=lambda ref:source,
                        check_runner=lambda argv,**kwargs:real_run(argv,capture_output=True,text=True,**kwargs))
        real_run=subprocess.run

        def observe(change,actor,execution,command,env,prompt,raw,last,stderr):
            calls.append(actor)
            return observed_fixture(runtime,change,actor,execution,command,prompt,raw,last,stderr,
                                    {'technical_verdict':'passed','questions':[],
                                     'provenance':{'model':runtime.policy(change,actor)['model']}})

        def native_run(argv,**kwargs):
            if 'sandbox' not in argv:return real_run(argv,**kwargs)
            import re
            marker=re.search(r'NATIVE_DENIALS_VERIFIED ([a-f0-9]+)',kwargs['input'])[1]
            return subprocess.CompletedProcess(argv,0,'NATIVE_DENIALS_VERIFIED '+marker+'\n','')

        with (patch('workflow_runtime.shutil.which',return_value=sys.executable),
              patch('workflow_runtime.subprocess.run',side_effect=native_run),
              patch.object(runtime,'_provider_metadata_current',return_value=True),
              patch.object(runtime,'provider_probe',side_effect=AssertionError('extra paid call forbidden')),
              patch.object(runtime,'_stage_command',return_value=[sys.executable]),
              patch.object(runtime,'_run_observed',side_effect=observe)):
            runtime.model_check()
            runtime.prepare(CHANGE)
            state=runtime._read(CHANGE)
            log=fixture.root/'handoffs/installation-probe';log.write_text('fixture observed installation')
            for actor,provider in (('producer','openai'),('reviewer','deepseek')):
                runtime._publish_readiness(state,{
                    'actor':actor,'provider':provider,'test_only':False,'exit_code':0,
                    'fresh_session':True,'native_denials_verified':True,'guard_command_observed':True,
                    'raw_log':str(log),'native_log':str(log),'log_sha256':sha(log),'native_log_sha256':sha(log)})
            runtime.verify(CHANGE)
            self.assertEqual(calls,[])
            for kind in ('business','architecture'):
                card=runtime.status(CHANGE)['pending_decision']
                self.assertEqual(card['kind'],kind)
                runtime.record_decision(CHANGE,{'kind':kind,'subject':card['subject'],'owner':'Owner',
                                                'source':{**source,'quote':source['text']}})
                runtime.next(CHANGE)
            self.assertEqual(runtime.status(CHANGE)['pending_decision']['kind'],'acceptance')
            runtime.verify(CHANGE)
            runtime.model_check()
        self.assertEqual(calls,['critic','producer','reviewer','docwriter','explainer'])
        self.assertEqual(runtime.status(CHANGE)['dispatches'],5)
