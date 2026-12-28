# tiny-mq

Класс K2.

- [INT-01](requirements/intents/INT-01-jakarta-messaging.md) задаёт цель и общие ограничения.
- [Карта покрытия Jakarta Messaging 3.1](docs/jms-spec/README.md) ведёт к принятым фактам и открытым SDD.
- [Единый контракт](openspec/README.md#единый-контракт) объясняет, как вести SDD в OpenSpec.
- [План работ и статусы](https://github.com/users/bas524/projects/2) ведёт координатор по [github-progress](.claude/skills/github-progress/SKILL.md).
- [PROJECT.md](PROJECT.md) и [ADR](arch/README.md) задают инварианты и команды проверок.
- [Калибровка AEF](.claude/chain/CALIBRATION.md) и [инструкции](AGENTS.md) описывают роли и запуск.
- [Базовый аудит](docs/reviews/2026-11-15-jakarta-baseline.md) сохраняет исторический срез ядра C++.

## Оснастка AEF

Единый вход `python3 -B .claude/chain/aef.py <operation> <change>` активирован.
По умолчанию используется `harness`. Профиль `cpp` для `server/src` и `clients/cpp` выбирается явно. [Приёмка M‑06](tasks/M-06-compact-runtime-provider-smoke.md).
[Контракт](openspec/changes/archive/2026-11-23-79-aef-journey-harness/proposal.md) · [Спецификация-факт](openspec/specs/aef-workflow/spec.md).
