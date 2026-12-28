## ADDED Requirements

### Requirement: Подписи и полнота API

Поставляемый Java SE клиент SHALL реализовать применимые classic, simplified и legacy интерфейсы и перегрузки jakarta.jms 3.1. Все обязательные методы имеют проверенную семантику; provider JAR не подменяет официальный API JAR. Рабочий минимум Java SE 11 подтверждается отдельным прогоном.

ID: `REQ-74-1`
Источник: repo:docs/jms-spec/61-java-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#interfaces-to-implement

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 1.1.5, 2.7–2.14, 4, 6–8; Javadoc 3.1.

#### Scenario: ApiSurfaceAndJavaBaseline

- **WHEN** собирается клиент, импортирующий только jakarta.jms, signature check сравнивает классы, smoke запускается на Java 11
- **THEN** интерфейсы и обязательные операции доступны, ни одна ветвь обязательного метода не оставлена заглушкой
- Test: `JavaProviderTest.ApiSurfaceAndJavaBaseline`

### Requirement: Администрируемые объекты и обнаружение

Factory и Destination SHALL поддержать требования JNDI к административной конфигурации, serializable/referenceable представлению и одновременному использованию; поддерживаются queue/topic и соответствующие legacy factories, получение объекта не открывает сеть.

ID: `REQ-74-2`
Источник: repo:docs/jms-spec/61-java-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#purpose

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 2.3, 5.1–5.3, 6.1.1, 6.1.3; Javadoc.

#### Scenario: AdministeredObjectsAndNaming

- **WHEN** несколько потоков получают factory и назначения JNDI, сериализуют, восстанавливают и запускают два подключения
- **THEN** провайдер восстанавливает настройки подключения и типы объектов; соединение появляется при вызове factory и ошибки аутентификации типизированы
- Test: `JavaProviderTest.AdministeredObjectsAndNaming`

### Requirement: Классический жизненный цикл

Connection SHALL соблюдать правила уникальности и момента установки clientID, metadata, ExceptionListener и start/stop/close. `ConnectionMetaData.getJMSXPropertyNames()` объявляет поддерживаемые имена, включая `JMSXDeliveryCount`, `JMSXGroupID` и `JMSXGroupSeq`. Выдача `JMSMessageID` соответствует уникальности в пределах установки после рестарта. Session, Producer, Consumer, Browser и временные цели закрываются в порядке зависимости и возвращают классы исключений, предусмотренные контрактом.

ID: `REQ-74-3`
Источник: repo:docs/jms-spec/03-client-id-and-lifecycle.md@27f35977fb299e736d6b46745bb8c0edc532d287#semantics

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 6.1.2–6.1.7, 6.2, 10.2–10.3.

#### Scenario: ClassicLifecycleAndMetadata

- **WHEN** повторяется одинаковый clientID, соединение останавливается с активным callback, выполняется cascading close и удалённый failure. Клиент читает метаданные и отправляет обычные сообщения до и после рестарта того же брокера
- **THEN** результаты жизненного цикла соответствуют контракту объектов. В метаданных есть все три указанных JMSX-имени, обычные ID имеют префикс `ID:` и различаются до и после рестарта
- Test: `JavaProviderTest.ClassicLifecycleAndMetadata`

### Requirement: JMSContext и цепочки JMSProducer

JMSContext SHALL поддержать создание отдельной сессии на общем подключении, auto-start, независимое закрытие context, chainable setters, typed send/receiveBody, стандартные значения параметров и runtime-исключения.

ID: `REQ-74-4`
Источник: repo:docs/jms-spec/02-jmscontext.md@27f35977fb299e736d6b46745bb8c0edc532d287#semantics

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 6.2, 7.2–7.3, 7.10, 8.4–8.8, 10.

#### Scenario: SimplifiedContextMatrix

- **WHEN** два контекста одного подключения в разных режимах, disable auto-start, смешанные типы тела и закрытие одного context
- **THEN** второй context сохраняет доступ, auto-start соответствует настройке, неверное тело и ack дают ожидаемый результат по матрице
- Test: `JavaProviderTest.SimplifiedContextMatrix`

### Requirement: Legacy domain API

Провайдер SHALL реализовать QueueConnectionFactory/QueueConnection/QueueSession/QueueSender/QueueReceiver и TopicConnectionFactory/TopicConnection/TopicSession/TopicPublisher/TopicSubscriber, включая Requestor и ограничения унаследованных методов на чужом домене.

ID: `REQ-74-5`
Источник: repo:docs/jms-spec/61-java-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#interfaces-to-implement

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 4.1–4.2, 9.2; Javadoc.

#### Scenario: LegacyDomainMatrix

- **WHEN** legacy клиенты выполняют PTP и pub/sub в одном запуске и вызывают все forbidden операции из таблицы §9.2
- **THEN** операции своего домена успешны, чужие вызовы дают IllegalStateException
- Test: `JavaProviderTest.LegacyDomainMatrix`

### Requirement: Исключения и сторонние сообщения

Провайдер SHALL преобразовать ошибки в точные JMSException/JMSRuntimeException и подклассы по методу, сохраняя errorCode и cause/linked exception где предусмотрено. При создании consumer или browser неверный селектор даёт `InvalidSelectorException` в checked API и `InvalidSelectorRuntimeException` в simplified API. Совместимая сторонняя реализация Message отправляется через стандартный контракт.

ID: `REQ-74-6`
Источник: repo:docs/jms-spec/61-java-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#interfaces-to-implement

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 3.12, 10, Javadoc 3.1.

#### Scenario: ExceptionsAndForeignMessages

- **WHEN** матрица создаёт ошибки selector, destination, security, format, closed, allocation и transaction, плюс сторонний Message
- **THEN** checked и simplified API возвращают объявленные классы, включая обе ошибки селектора. Причинные данные сохраняются без секретов, сторонний конверт читается
- Test: `JavaProviderTest.ExceptionsAndForeignMessages`

### Requirement: Приоритет настроек отправителя

Провайдер SHALL в classic и legacy API применять настройки конкретного send поверх дефолтов
producer для delivery mode, priority и TTL. В simplified API свойства и клиентские заголовки,
установленные на JMSProducer, имеют приоритет над соответствующими значениями входного Message.
Send с телом использует ту же конфигурацию. Проверяются unset, override и clearProperties.

ID: `REQ-74-7`
Источник: repo:docs/jms-spec/02-jmscontext.md@27f35977fb299e736d6b46745bb8c0edc532d287#semantics

Основание — §§7.4–7.6 [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html).

#### Scenario: ProducerOverrides

- **WHEN** один и тот же Message и typed send используют conflicting defaults, per-send параметры и свойства с одинаковыми именами.
- **THEN** фактические значения сообщений соответствуют матрице источников и сброса, настройки другого producer не изменились.
- Test: `JavaProviderTest.ProducerOverrides`
