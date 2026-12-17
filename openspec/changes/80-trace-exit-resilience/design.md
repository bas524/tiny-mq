# Design

## Architecture
Применяется ADR-0006@4776c4f54011efcfefcaff558e256b0c82afcd43, Решение 1–3 к Trace::~Trace. Новый API и архитектурные решения не вводятся. Способ удержания исключений, восстановления глубины и безопасной диагностики выбирает Producer в пределах существующего компонента. Если основной канал бросает при любом log, диагностика с контекстом должна оставаться безопасной и наблюдаемой.

## Rollback
Отменить продуктовую дельту в выделенной ветке без изменения принятого ADR и main.

## Entity inventory
| Сущность | Kind | Роль |
|---|---|---|
| Trace | concept | Трассировка в server/src/support/LogTracer.cpp |
| TraceExitLoggingFailure | concept | Защищённый контроль в tests/StorageWorkerResilienceTest.cpp |
