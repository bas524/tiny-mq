# Connection

## Purpose

`Connection` / `ConnectionFactory` / `ConnectionMetaData` (спеки 01, 03): жизненный цикл
соединения, `clientID`, метаданные провайдера и перечень JMSX-свойств, которые брокер
понимает. Здесь пока только вклад спеки 24; остальное — бэкфилл садовника.

## Requirements

### Requirement: JMSX property names advertised
`ConnectionMetaData::jmsxPropertyNames` SHALL contain exactly `JMSXDeliveryCount` and
`JMSXDeadLetterReason` — the JMS-defined delivery count property (JMS 2.0 § 3.5.9) and the
provider-specific dead-letter reason property introduced by spec 24.

#### Scenario: JmsxPropertyNamesListed

- **WHEN** `ConnectionMetaData::jmsxPropertyNames` is read
- **THEN** it contains exactly `JMSXDeliveryCount` and `JMSXDeadLetterReason`
- Test: `DlqTest.JmsxPropertyNamesListed`

### Requirement: Синхронное получение и lifecycle
Локальная C++ Connection SHALL начинаться в stopped. Start разрешает получение, stop блокирует новые
выдачи и ждёт завершения выполняющихся listener. Операции повторяемы. Send разрешён в обоих
состояниях. Ожидание receive с конечным тайм-аутом продолжается и в stopped; бюджеты ожидания
положительны и измеряются steady clock. C++ методы receive() и receive(0) ждут до сообщения
или закрытия, receive(timeout) использует миллисекунды при timeout > 0, отрицательный timeout
отклоняется, receiveNoWait сразу возвращает пустой результат при отсутствии доступной записи.
Существующий recv(usec_timeout) сохраняет микросекунды и прежние значения: 0 — без ожидания,
отрицательное — бессрочно. Он подчиняется тому же барьеру доставки. Существующие клиенты,
использующие получение без start, должны вызвать start. При close незавершённое получение
возвращает пустой результат, если запись ещё не была передана приложению. Consumer close ждёт
выхода блокированного receive и не влияет на уже полученные квитирования или транзакцию.
Закрытые объекты отклоняют новые операции. При вызове receive у consumer в сессии с активной
асинхронной доставкой применяется IllegalStateException.

После действующих барьеров явный `Session::close()` при ещё открытом
Connection SHALL прекратить владение её producer и consumer и
освободить ёмкость массива подготовленных отправок. Если Connection
уже закрывается, сохраняются владение и порядок уничтожения.
Внешние сильные ссылки сохраняют закрытые producer и consumer,
а объект Session сохраняется у Connection.
Освобождение следует существующему
[порядку закрытия](../../changes/archive/2026-12-15-18-session-close-resources/design.md#architecture), включая первую
ошибку, закрытие остальных ресурсов и повторный close.

ID: `REQ-72-2`
Источник: repo:openspec/specs/connection/spec.md@f0509cd1e4b7e127cef0894e60e04f9193ba4c8b#requirement-синхронное-получение-и-lifecycle
Источник: repo:openspec/changes/18-session-close-resources/proposal.md@1670e7a4687f3167b849867af776d170e05be2ca#outcome
Источник: repo:openspec/changes/18-session-close-resources/proposal.md@1670e7a4687f3167b849867af776d170e05be2ca#success-criteria
Источник: repo:arch/0005-session-threading-model.md@f0509cd1e4b7e127cef0894e60e04f9193ba4c8b#решение
Источник: repo:openspec/specs/jakarta-session-delivery/spec.md@f0509cd1e4b7e127cef0894e60e04f9193ba4c8b#REQ-72-4
Источник: repo:docs/jms-spec/28-receive-no-wait.md@9f7983c0054636a6686f9928831c8c53dfbd3679#semantics

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 6.1.4–6.1.7, 6.2.5, 8.4–8.8.

#### Scenario: ReceiveLifecycle

- **WHEN** пустая, stopped и ready очередь прогоняются с контролируемым тайм-аутом, start/stop и закрытием в другом потоке
- **THEN** нет ранней выдачи при stopped, без ожидания возвращается null, blocking-вызов завершается при close согласно Javadoc
- Test: `DeliveryContractTest.ReceiveLifecycle`

#### Scenario: SessionCloseReleasesOwnedResources

- **WHEN** в сессии `SESSION_TRANSACTED` готовится отправка без commit, тест отпускает сильные ссылки на синхронные producer и consumer без listener и completion, сохраняет отдельный producer и вызывает `Session::close()`. Сценарий выполняется для persistent и non-persistent отправок.
- **THEN** слабые ссылки, живые до вызова close, истекают к возврату инициирующего close при живом соединении. Прежняя `Session&` сохраняет ID и режим `SESSION_TRANSACTED` и допускает повторный close. Вызов `createProducer` на закрытой сессии и поздний `setClientID` дают `IllegalStateException`. Удерживаемый producer остаётся доступен через внешний `shared_ptr`, а попытка отправить через него корректное сообщение, созданное до закрытия, выдаёт `IllegalStateException`.
- Test: `DeliveryContractTest.SessionCloseReleasesOwnedResources`

#### Scenario: ConnectionCloseRetainsListenerOwnedResources

- **WHEN** внешний `Connection::close()` закрывает сессию с consumer, у которого listener владеет захваченным состоянием. Тест наблюдает consumer и захваченное состояние через слабые ссылки.
- **THEN** обе слабые ссылки остаются живы после `Connection::close()` и истекают при уничтожении Connection.
- Test: `DeliveryContractTest.ConnectionCloseRetainsListenerOwnedResources`

#### Scenario: SessionClose Releases Staged Send Capacity

- **WHEN** Reviewer сверяет `Session::close()`, очистку `TransactionBuffer` и вызовы очистки в `commit/rollback` на точном SHA кандидата.
- **THEN** Reviewer подтверждает гарантированное освобождение прежнего backing allocation массива staged sends на ветви открытого Connection, например обменом с пустым временным вектором, который уничтожается до завершения close, либо эквивалентной операцией. Одного `shrink_to_fit()` недостаточно. `commit/rollback` живой сессии сохраняют прежнее переиспользование ёмкости.
- **AND** Reviewer сверяет сохранение порядка из `Session.cpp:39–65` и `Consumer.cpp:331–388` на `f0509cd`: ранний отказ из своего callback, отказ shutdown до finalization, продолжение после ошибок close consumer или возврата claims, финальный выход receive admission pins, выбор ветви под мьютексом Connection, сохранение владельцев на пути Connection close, отметку closed под мьютексом Session и уничтожение отделённого состояния после обоих unlock до проброса первой ошибки. Reviewer проверяет отсутствие обращения инициатора к `this` или Connection с начала уничтожения отделённых объектов. При живом внешнем владельце Connection деструктор захвата может вызвать Session close или Connection close в рамках ADR-0005. Reviewer также подтверждает, что деструкторный путь не берёт новый lock Connection даже при неопубликованной сессии или повторном teardown после ошибки shutdown (`Connection.cpp:30–36`, `Connection.h:82–84` на `f0509cd`). Буфер приватен, области мьютексов сверяются по коду, а целевой отказной инъекции для teardown нет. Поведение consumer под внешним `shared_ptr` после `Session::close()` и `Connection::close()` проверяет существующий `DeliveryContractTest.ListenerModeMatrix`.
- Test: `manual`

#### Scenario: SessionClose Hot Path Budget

- **WHEN** на mini-PC в одном окружении точный кандидат сравнивается с SHA актуальной `main`, зафиксированным при старте замера, по [15 штатным путям](../../../benchmarks/baseline.md#baseline-main-от-24112026) профиля `cpp-nfr`. Существующие `WireOperationsProfile/1` и `/2` сравниваются на тех же ревизиях, поскольку loopback-команды используют изменяемое ядро сессий. Обе проверки используют ABBA по девять измеряемых повторов на сторону и CPU всего процесса с учётом storage workers.
- **THEN** CPU CV каждой стороны не превышает 5%, рост медианы CPU time/op каждого сравниваемого пути не превышает +5%. Точные команды, обе ревизии и сырые результаты NFR сохраняются. Сравнение wire использует [принятый профиль REQ-73-2](../jakarta-broker-transport/spec.md#scenario-wireoperationsbaseline) и его операцию SEND, RECEIVE, ACK_SESSION. Существующий baseline сохраняется.
- **AND** серия с CPU CV выше 5% непригодна. Допустим один повтор с сохранением исходной и повторной серий по [nfr-gate](../../../.claude/skills/nfr-gate/SKILL.md). Повторный шум и устаревшая база не дают pass. SHA `main` сверяется при допуске NFR и перед публикацией.
- Test: `NfrGateTest.DeliveryHotPathBudget`
