# Design

## Architecture
Применяется ADR-0006@4776c4f54011efcfefcaff558e256b0c82afcd43, Решение 1–3 к Trace::~Trace. Новый API не вводится. Owner уточнил резервную диагностику для этого пилота: сначала `poco_error`, при его отказе — метка трассы в `stderr`; исключения удерживаются и на пути диагностики. Удержание исключений end logging и диагностического пути следует ADR-0006, Решение п.1: `catch (const Poco::Exception&)`, `catch (const std::exception&)`, `catch (...)`; ни одно исключение не выходит из деструктора. Организация этих обработчиков без обязательного дублирования кода, восстановление глубины и форма диагностики остаются выбором Producer в пределах компонента и закреплённых критериев. Если основной канал бросает при любом log, диагностика с контекстом должна оставаться безопасной и наблюдаемой.

Сверка источника: R2 binding, Constraints и `repo:arch/0006-destructors-must-not-throw.md@4776c4f54011efcfefcaff558e256b0c82afcd43#решение` содержат одну редакцию `4776c4f54011efcfefcaff558e256b0c82afcd43`. Git разрешает её как commit; blob ADR в этой редакции и текущий файл совпадают: `d1d1946fccc2dbc928bd669910f5cf71758301e4`. Это техническая сверка, не новое решение Owner.

Уточнение критериев по уже защищённому тесту, без усиления: минимальный проверяемый контекст — метка `trace_exit_probe` в stderr (tests/StorageWorkerResilienceTest.cpp:108). Глубина восстанавливается до значения перед соответствующим Trace; наблюдение через точные строки следующей обычной и вложенной трассы (:90–97), не через новый API. Ожидаются `beg trace_after_failure`, `>beg trace_nested`, `>end trace_nested`, `end trace_after_failure`; Trace(nullptr, "trace_disabled") не выдаёт записи и не изменяет вложенность.

## Rollback
Отменить продуктовую дельту в выделенной ветке без изменения принятого ADR и main.

## Entity inventory
| Сущность | Kind | Роль |
|---|---|---|
| Trace | type | Трассировка в server/src/support/LogTracer.cpp |
| TraceExitLoggingFailure | test-suite | Защищённый контроль в tests/StorageWorkerResilienceTest.cpp |
