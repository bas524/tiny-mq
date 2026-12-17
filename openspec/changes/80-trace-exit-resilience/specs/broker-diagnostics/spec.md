## ADDED Requirements

### Requirement: Trace exit logging resilience
ID: REQ-80-1
Тип: новое.
Источник: repo:arch/0006-destructors-must-not-throw.md@4776c4f54011efcfefcaff558e256b0c82afcd43#решение
Источник: repo:requirements/intents/INT-01-jakarta-messaging.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#ограничения

Trace destructor SHALL удерживать исключения end logging, сохранять диагностику с контекстом безопасно даже при отказе канала на каждом log и восстанавливать глубину вложенности. Обычная и выключенная трассировка SHALL сохранять поведение. Требование применяет ADR-0006, Решение 1–3, без изменения API или гарантий хранения.

#### Scenario: End logging failure and controls
- WHEN канал бросает при end trace, в том числе при повторной диагностике
- THEN процесс продолжает работу без выхода исключения из деструктора, доступна безопасная диагностика с контекстом, следующая трассировка имеет восстановленную глубину; обычный и выключенный trace проходят контроль.
- Test: `StorageWorkerResilienceTest.TraceExitLoggingFailure`
