## ADDED Requirements

### Requirement: Локальный read-only health и backlog

ID: REQ-82-1
Источник: repo:docs/jms-spec/73-jakarta-broker-transport.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-73-6
Источник: repo:arch/0009-destination-claim-and-ownership.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#решение

Тип: новое уточнение локальной эксплуатационной части REQ-73-6. Broker SHALL предоставлять согласованный в design локальный снимок lifecycle и ready-set occupancy обычной постоянной queue без изменения доставки. Полный REQ-73-6 не закрывается.

#### Scenario: Lifecycle
- **WHEN** читаются новый, запущенный, останавливаемый и остановленный экземпляры
- **THEN** health соответствует design; обычный wire smoke не меняется
- Test: `OperatorSnapshotTest.Lifecycle`

#### Scenario: ReadyBacklog
- **WHEN** на изолированной queue размещены известные записи и последовательно выполняются claim, ACK и recover
- **THEN** точный backlog совпадает с ready-set на каждой покоящейся границе; повторное чтение не меняет доставку и сообщения
- Test: `OperatorSnapshotTest.ReadyBacklog`

#### Scenario: TransactionAndDelay
- **WHEN** есть staged sends до commit, rollback и сообщения с delivery delay либо scheduled retry
- **THEN** staged и scheduled вне bands не учитываются; snapshot staged выполняется до запуска commit; preparation hook освобождается до snapshot и ожидания завершения commit, поэтому отсутствие prepared под удерживаемым hook не проверяется; committed/recovered записи учитываются по физическому присутствию; тест использует управляемые часы и readiness barriers без sleep oracle
- Test: `OperatorSnapshotTest.TransactionAndDelay`

#### Scenario: MissingAndArguments
- **WHEN** читаются отсутствующая и пустая queue, пустое имя и injected broker без Exchange
- **THEN** nullopt отличается от 0; очередь не создаётся; ошибки соответствуют design; по закреплённому условию пакета пустое имя при отсутствующем Exchange также даёт Poco::InvalidArgumentException
- Test: `OperatorSnapshotTest.MissingAndArguments`

#### Scenario: ConcurrentSnapshot
- **WHEN** параллельно идут send/receive и чтения в одной queue, затем все writers остановлены
- **THEN** снимки безопасны, не создают claims и не дублируют выдачу; после quiescence точный остаток совпадает с независимым учётом отправленных и ACK; отдельный TSan прогон не обнаруживает races
- Test: `OperatorSnapshotTest.ConcurrentSnapshot`

#### Scenario: OccupancyAndPrivacy
- **WHEN** в ready bands остаётся expired запись и читается снимок
- **THEN** метрика учитывает физическую occupancy без TTL cleanup, результата с headers/body/message ID нет; последовательность доставки до/после чтения сохраняется
- Test: `OperatorSnapshotTest.OccupancyAndPrivacy`

## Критерий inherited cpp-nfr для REQ-82-1

Runtime M-23 автоматически требует действующий cpp-nfr. Сохраняются бюджеты, 15 hot/delivery путей и применимые транспортные измерения обоих профилей по существующей методике nfr-gate: CPU +5%, CV ≤5%, paired ABBA девять повторов на сторону. Это критерий REQ-82-1, а не новое требование или новый GTest. Результаты фиксируются существующим Runtime журналом; отсутствие результата не означает pass.

## Независимые структурные критерии REQ-82-1
- Review: `REQ-82-1.PreparedOccupancy` — Reviewer самостоятельно проверяет Session.cpp:399–424 и Destination.cpp:55–77: сумма физических bands учитывает уже вставленные неопубликованные prepared. Hook до вставки этого не доказывает; новый hook вне области. Доставка сохраняет publication barrier ADR-0010.
- Review: `REQ-82-1.SnapshotCostAndLocks` — Reviewer по реализации подтверждает сумму десяти deque::size без O(backlog) обхода, per-message allocation, сериализации и I/O в критической секции; registry lock отпущен до delivery lock; новые счётчики на send/receive отсутствуют. Это структурные свойства данного API, отдельные от inherited cpp-nfr. Невозможность установить их блокирует приёмку.

- Review: `REQ-82-1.WorkerCreationFailure` — Reviewer самостоятельно проверяет все выходы startLoopback при исключении создания worker после установки started: нет опубликованного успешного старта, health остаётся not_started, health не выдаёт started=true за успешный running; внутренний started на базе может оставаться true, повторный start не получает новой гарантии. Это структурная проверка реализации, не исполненный bind-failure тест; отсутствие подтверждения блокирует приёмку.

## Уточнение Lifecycle v0.7
Защищённый Lifecycle проверяет безопасное чтение health параллельно stop и завершению worker по согласованному варианту A. ConcurrentSnapshot и Lifecycle включаются в обязательный TSan-прогон. Lifecycle требует loopback и выполняется доверенным контуром без выдачи сети модели; отказ среды не считается подтверждением корректности. Конкурентный startLoopback в контракт не входит.
