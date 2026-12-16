# M-12 — Opus 5.5 для критика по умолчанию

- **Класс** — сопровождение оснастки
- **Статус** — в работе
- **Autonomy Level** — R2
- **Заведено** — 2026-12-06 по согласованию Owner
- **Owner** — Alexander B.

## Symptom

На основной ветке Native Runtime поддерживает OpenAI и DeepSeek.
Указание `claude-opus-5-5` для критика приводит к
`unapproved model provider`. Ручная проверка v0.14 уже использовала
Opus 5.5 через корпоративный шлюз.

## Spec ref

[REQ-79-4](../openspec/specs/aef-workflow/spec.md#requirement-изоляция-и-независимость)
закрепляет изоляцию этапов и независимость ролей.

## Cause

Маршрут Claude Code для корпоративного шлюза проверен в M-09 и остаётся
в отдельной ветке. Конфигурация критика основной ветки указывает DeepSeek.

## Done criteria

- Новый checkpoint закрепляет `claude-opus-5-5` для критика. Native Runtime
  допускает эту модель только для критика через корпоративный Messages.
- Наблюдатель сверяет фактическую модель, отдельную сессию и отсутствие
  инструментов и MCP. Несовпадение или сбой закрывают выполнение.
- Сохраняются границы ролей, синтетические пробы фактических провайдеров,
  проверка ограничений ОС и привязка ранее созданного checkpoint к его моделям.
- Правила проекта закрепляют назначение профильных агентов и согласование
  смены модели или провайдера владельцем.

## Target files

- `tasks/M-12-opus-default-critic.md`
- `AGENTS.md`
- `.claude/agents/spec-critic.md`
- `.claude/chain/CALIBRATION.md`
- `.claude/chain/chain.env`
- `.claude/chain/workflow_runtime.py`
- `.claude/chain/tests/test_workflow_runtime.py`

## Evidence

Оператор выполнил штатную `provider-probe` для роли critic на отдельной
синтетической рабочей копии. Наблюдатель подтвердил `claude-opus-5-5`,
новую сессию без инструментов и MCP, выполнение проверок ограничений ОС
и код выхода 0. [Свидетельство](../handoffs/current/m-12/opus-probe/receipt.json)
· [Проверка ОС](../handoffs/current/m-12/opus-probe/native.json)
· [Поток событий](../handoffs/current/m-12/opus-probe/provider.jsonl).

Прошли 5 адресных проверок и 53 теста оснастки. Два теста с отдельным
разрешением на реальный запуск пропущены. Валидация OpenSpec, проверка
слотов и `git diff --check` завершились успешно.
[Адресные проверки](../handoffs/current/m-12/logs/opus-targeted.log)
· [Полный прогон](../handoffs/current/m-12/logs/verify-final.log).

Независимое ревью через DeepSeek Pro завершилось с одобрением.
[Ревью](../handoffs/current/m-12/reviewer-result.md).
