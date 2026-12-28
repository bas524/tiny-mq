## ADDED Requirements

### Requirement: TLS, проверка личности и прав

Удалённый режим SHALL проверять личность, сертификат и полномочие для send, consume, browse, создания/удаления и admin. Ошибки не раскрывают credentials или содержимое запрещённого назначения.

ID: `REQ-73-3`
Источник: repo:docs/jms-spec/41-authn-authz-tls.md@27f35977fb299e736d6b46745bb8c0edc532d287#semantics

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 6.1.1, 10.3; локальная политика.

#### Scenario: TlsAndAuthorization

- **WHEN** проверяются ошибочные сертификаты, отсутствие credentials, чужой temporary/handle и операция вне ACL
- **THEN** операции отклонены по политике, secrets отсутствуют в ответе и логах, авторизованный клиент успешно работает
- Test: `WireContractTest.TlsAndAuthorization`

### Requirement: Ограничения ресурсов

Транспорт SHALL ограничить входные кадры, накопленные неподтверждённые данные, in-flight и буфер медленного consumer по задокументированным пределам. Перегрузка имеет ограниченное ожидание или типизированный отказ и не исчерпывает ресурсы соседней сессии.

ID: `REQ-73-4`
Источник: repo:docs/jms-spec/42-flow-control.md@27f35977fb299e736d6b46745bb8c0edc532d287#proposed-design

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), §1.1.4 и §4.2.9; локальная политика.

#### Scenario: BoundedBackpressure

- **WHEN** медленный consumer удерживает credit, второй клиент работает, неподдерживаемый размер и heartbeat timeout вводятся отдельно
- **THEN** лимиты наблюдаемы, вторая сессия продолжает работать, ресурсы первого соединения освобождаются
- Test: `WireContractTest.BoundedBackpressure`

### Requirement: C++ клиент и совместимость конфигурации

Проект SHALL предоставить C++ библиотеку с in-process и network входами, едиными типами конверта и документированным соответствием ошибок. Существующий API продолжает собираться на прежнем fixture либо меняется через утверждённую миграцию.

ID: `REQ-73-5`
Источник: repo:docs/jms-spec/60-cpp-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#scope-split

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § ADR-0003, ADR-0004; расширение tiny-mq.

#### Scenario: CppClientBackendParity

- **WHEN** один тестовый C++ сценарий запускает оба backend, транспорт теряет соединение во время операции
- **THEN** данные и наблюдаемая семантика совпадают для общих операций, сетевой исход доступен через ошибку, старый fixture собирается
- Test: `WireContractTest.CppClientBackendParity`

### Requirement: Эксплуатация и сетевой бюджет

Проект SHALL дать оператору конфигурацию назначения, health, счётчики backlog/ack/reject/recovery и защищённую интроспекцию. Для сетевого пути до изменения формируется baseline, после — ABBA с девятью повторами и порогом +5% CPU time/op к принятой базовой реализации.

ID: `REQ-73-6`
Источник: repo:docs/jms-spec/43-admin-introspection.md@27f35977fb299e736d6b46745bb8c0edc532d287#semantics

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), §1.1.4; локальные ADR и НФТ.

#### Scenario: OperationalProfile

- **WHEN** standalone broker поднимается с тестовой конфигурацией, затем его перезапускают под нагрузкой
- **THEN** оператор видит состояния без раскрытия данных, новые маршруты имеют воспроизводимую линию сравнения, существующий горячий путь в бюджете
- Test: `WireContractTest.OperationalProfile`

### Requirement: Административные параметры доставки

Брокер SHALL поддерживать выбранную опциональную возможность §3.4.12. Переназначение delivery
mode, priority, TTL и delay задаётся отдельно для назначения. Если правило активно, фактические
заголовки на стороне send и receive отражают значения правила и часы из 72. Правило без
указанного параметра сохраняет действующее значение клиентского send.

ID: `REQ-73-7`
Источник: repo:docs/jms-spec/43-admin-introspection.md@27f35977fb299e736d6b46745bb8c0edc532d287#semantics

Основание — §3.4.12 [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html).

#### Scenario: AdministrativeSendOverrides

- **WHEN** оператор задаёт по одному и все четыре параметра, клиенты посылают сообщения с конфликтующими и незаданными значениями, выполняют транзакционные и обычные отправки.
- **THEN** обе стороны видят выбранные mode, priority, expiration и deliveryTime. Время и гарантия доставки следуют фактическим параметрам.
- Test: `WireContractTest.AdministrativeSendOverrides`
