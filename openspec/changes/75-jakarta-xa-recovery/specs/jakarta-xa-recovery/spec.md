## ADDED Requirements

### Requirement: Поверхность XA

Профиль tiny-mq SHALL предоставить XAConnectionFactory/XAConnection/XASession/XAJMSContext и legacy XA factories/sessions, связать их с XAResource и передать управление commit/rollback менеджеру транзакций. Ограничения прямых commit/rollback отражаются предусмотренными исключениями.

ID: `REQ-75-1`
Источник: repo:docs/jms-spec/32-xa-transactions.md@27f35977fb299e736d6b46745bb8c0edc532d287#jms-reference

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 6.2.8, 11.3.1–11.3.5; Javadoc XAResource.

#### Scenario: XaSurfaceAndOwnership

- **WHEN** менеджер получает ресурсы по classic, simplified и legacy путям и пытается выполнить прямой commit/rollback
- **THEN** одна и та же ветвь управляется TM, запрещённые вызовы имеют правильные типы исключений
- Test: `XaRecoveryTest.XaSurfaceAndOwnership`

### Requirement: Протокол XA

Ресурс SHALL реализовать start/end с флагами join/resume/suspend, prepare/read-only, 1PC, 2PC commit, rollback, recovery scan, timeout, isSameRM и forget с предусмотренными XA error codes.

ID: `REQ-75-2`
Источник: repo:docs/jms-spec/32-xa-transactions.md@27f35977fb299e736d6b46745bb8c0edc532d287#decision-point

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 11.3.5; Javadoc XAResource.

#### Scenario: XaTransitionMatrix

- **WHEN** таблица покрывает разрешённые и неверные Xid/переходы, timeout и повторный запрос при потере ответа
- **THEN** видимость и коды XA соответствуют протоколу, повтор не создаёт второй эффект
- Test: `XaRecoveryTest.XaTransitionMatrix`

### Requirement: Две устойчивые ветви

Профиль SHALL восстанавливать prepared ветви после принудительного рестарта и завершать 2PC по решению TM вместе с независимым durable RM. Подготовленные сообщения не видны потребителю до commit; rollback возвращает вход и убирает выход.

ID: `REQ-75-3`
Источник: repo:docs/jms-spec/32-xa-transactions.md@27f35977fb299e736d6b46745bb8c0edc532d287#decision-point

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 11.3, 12.3; Javadoc XAResource.

#### Scenario: TwoResourceCrashRecovery

- **WHEN** TM вводит отказ между prepare и решением, затем recovery полного и прерванного scan, с commit и rollback отдельными сценариями
- **THEN** список recovery содержит нужные Xid, обе ветви приходят к решению TM без частичного применения
- Test: `XaRecoveryTest.TwoResourceCrashRecovery`

### Requirement: Защита от несовместимого отката

Проект SHALL блокировать откат к сборке без чтения XA-журнала при незавершённой ветви или неподдерживаемом формате и выдавать диагностику без изменения журнала.

ID: `REQ-75-4`
Источник: repo:tasks/M5-robustness-and-ops.md@27f35977fb299e736d6b46745bb8c0edc532d287#m5-3-p1-восстановление-персистентности-при-рестарте

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § Локальная гарантия данных; §11.3.

#### Scenario: XaDowngradeGuard

- **WHEN** сборка после prepare пытается открыть журнал в режиме downgrade до и после завершения всех ветвей
- **THEN** несовместимое открытие безопасно отклонено, штатный откат подтверждён отдельным прогоном
- Test: `XaRecoveryTest.XaDowngradeGuard`
