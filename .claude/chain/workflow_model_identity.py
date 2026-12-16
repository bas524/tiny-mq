"""Model identity for the protected Native Runtime registry and journal."""
import re


def unique_object(pairs):
    value = {}
    for key, item in pairs:
        if key in value:
            raise ValueError('duplicate workflow registry key: ' + key)
        value[key] = item
    return value


def bind_models(policy, models, active_roles):
    if policy is None:
        raise ValueError('add model_identity to .claude/chain/workflow-checks.json and prepare a fresh checkpoint')
    if (not isinstance(policy, dict) or set(policy) != {'bindings', 'different_families'}
            or type(policy['different_families']) is not bool
            or not isinstance(policy['bindings'], dict) or not policy['bindings']):
        raise ValueError('invalid model_identity registry section')
    families = {}
    bindings = policy['bindings']
    for name, entry in bindings.items():
        if (not isinstance(name, str) or not name or name != name.strip() or '\0' in name
                or not isinstance(entry, dict) or set(entry) != {'id', 'family'}
                or any(not isinstance(item, str) or not re.fullmatch(r'[a-z0-9][a-z0-9._-]*', item)
                       for item in entry.values())):
            raise ValueError('invalid model_identity binding')
        if families.setdefault(entry['id'], entry['family']) != entry['family']:
            raise ValueError('model_identity id belongs to multiple families: ' + entry['id'])
    problems, bound = [], {}
    for role in active_roles:
        model = models[role]
        if model not in bindings:
            problems.append('missing model_identity binding for ' + role)
        else:
            bound[role] = {'model': model, **bindings[model]}
    if 'producer' in bound:
        author = bound['producer']
        problems.extend(f'producer and {role} use the same model ({author["id"]})'
                        for role, entry in bound.items() if role != 'producer' and entry['id'] == author['id'])
        if (policy['different_families'] and 'reviewer' in bound
                and author['family'] == bound['reviewer']['family']):
            problems.append(f'producer and reviewer use the same family ({author["family"]})')
    if problems:
        raise ValueError('model_identity preflight: ' + '; '.join(problems))
    return bound


def execution_identity(binding, outcome):
    observation = outcome.get('model_observation', {'status': 'declared'})
    if observation == {'status': 'declared'}:
        return {**binding, 'model_identity': 'declared'}
    if observation == {'status': 'observed', 'id': binding['id']}:
        return {**binding, 'model_identity': 'observed'}
    if observation == {'status': 'conflict'}:
        reason = 'adapter reported a model identity conflict'
    elif (isinstance(observation, dict) and set(observation) == {'status', 'id'}
          and observation['status'] == 'observed' and isinstance(observation['id'], str)
          and re.fullmatch(r'[a-z0-9][a-z0-9._-]*', observation['id'])):
        reason = 'observed model id differs from assignment'
    else:
        reason = 'invalid trusted model observation'
    return {**binding, 'model_identity': 'conflict', 'model_identity_reason': reason}


def validate_role_claim(claim, model):
    provenance = claim.get('provenance')
    if not isinstance(provenance, dict) or provenance.get('model') != model:
        raise ValueError('role provenance.model differs from the assigned model')
    # A role claim is never observation evidence. Do not copy asserted identity
    # fields into the result retained alongside the independently bound journal entry.
    reserved = ('model', 'id', 'family', 'model_observation', 'model_identity',
                'model_identity_reason', 'request_hash', 'before_subject', 'after_subject')
    return {key: value for key, value in claim.items() if key not in reserved}
