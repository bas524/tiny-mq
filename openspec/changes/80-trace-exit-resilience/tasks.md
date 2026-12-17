# Tasks

## Autonomy Level
R2 по исходному пакету M-21 2706c98b78a0; перечисленные Git-действия исполняет доверенный контроллер в разрешённой ветке.

## Stop-conditions
Конфликт ADR, новый смысл, изменение INT, границ, риска, исчерпание сквозных квот или отказ шлюза останавливают зависимую работу. Producer не пишет защищённый тест или контракт. Приёмка и архив до Owner PR-решения запрещены.

## Scope
```json
{
  "target_files": [
    "server/src/support/LogTracer.cpp",
    "tests/StorageWorkerResilienceTest.cpp",
    "openspec/changes/80-trace-exit-resilience/.openspec.yaml",
    "openspec/changes/80-trace-exit-resilience/proposal.md",
    "openspec/changes/80-trace-exit-resilience/design.md",
    "openspec/changes/80-trace-exit-resilience/tasks.md",
    "openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md"
  ]
}
```

## Work
- [ ] Controller закрепляет контракт и защищённый тест, подтверждает красный прогон на базе и обычный контроль.
- [ ] Независимый Critic проверяет применимость ADR до кода.
- [ ] Producer исправляет только LogTracer.cpp.
- [ ] Независимое ревью и обязательные cpp шлюзы; DocWriter обновляет только материалы изменения.

## Evidence
Результаты и расход учитываются в существующем журнале Native Runtime; автономный пилот отделён от предварительного воспроизведения.

## Results
```json
{"status":"draft","code_head":"8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8","evidence":[]}
```

## Owner decisions
```json
[]
```
