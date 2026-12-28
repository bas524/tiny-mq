## ADDED Requirements

### Requirement: ConnectionConsumer и пул сессий

Профиль SHALL поддержать серверные методы создания consumer, включая предусмотренные durable/shared варианты, ServerSession и ServerSessionPool, Session.run и Session MessageListener. Не более maxMessages передаётся сессии за назначение, доставка внутри каждой сессии последовательна.

ID: `REQ-76-1`
Источник: repo:docs/jms-spec/61-java-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#interfaces-to-implement

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 11.2, 11.4; Javadoc.

#### Scenario: ServerSessionPoolDelivery

- **WHEN** контейнер предоставляет пул с двумя сессиями, ограничением maxMessages и выборкой selector
- **THEN** параллелизм наблюдается между сессиями, порядок и transaction ownership сохраняются внутри сессии
- Test: `EeContractTest.ServerSessionPoolDelivery`

### Requirement: Контейнерные ограничения и JTA

EE профиль SHALL различать application client, web и Enterprise Beans среды, соблюдать один активный session где требуется, запретные операции и фактическую матрицу поведения выбранного ack mode с активной и отсутствующей JTA. Async send в web/EJB явно отклоняется как политика проекта при разрешённой сигнатуре ошибки.

ID: `REQ-76-2`
Источник: repo:docs/jms-spec/32-xa-transactions.md@27f35977fb299e736d6b46745bb8c0edc532d287#jms-reference

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 7.3.5, 12.2–12.3.

#### Scenario: ContainerRestrictionsMatrix

- **WHEN** таблица параметров createSession/createContext, forbidden методов, async send и commit прогоняется в применимых средах
- **THEN** JTA управляет фиксацией, вне JTA работают предписанные правила, исключения различают обязательные и выбранные проектом ветви
- Test: `EeContractTest.ContainerRestrictionsMatrix`

### Requirement: Внедрение и именование

Полный профиль SHALL обеспечить внедрение JMSContext с JMSConnectionFactory, JMSPasswordCredential, JMSSessionMode, DefaultJMSConnectionFactory, а также resource definitions factory и destination, включая повторяемые аннотации 3.1. Одинаковые наборы аннотаций делят underlying context в области JTA/request; завершение области его закрывает.

ID: `REQ-76-3`
Источник: repo:docs/jms-spec/02-jmscontext.md@27f35977fb299e736d6b46745bb8c0edc532d287#jms-reference

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 12.4, A.1; Javadoc аннотаций.

#### Scenario: InjectionAndResourceDefinitions

- **WHEN** fixture определяет несколько ресурсов, использует повторяемые определения и два injected context с совпадающими ключами, меняет транзакцию и запрос
- **THEN** lookup и инъекция разрешаются, scope и reuse наблюдаемы, каждый запрещённый метод injected context даёт IllegalStateRuntimeException
- Test: `EeContractTest.InjectionAndResourceDefinitions`

### Requirement: Адаптер и MDB

Выбранный профиль SHALL поставлять RAR с outbound pooling и inbound endpoint activation/deactivation и recovery. ActivationSpec поддерживает destinationLookup, connectionFactoryLookup, destinationType, messageSelector, acknowledgeMode, subscriptionDurability, clientId и subscriptionName с их применимостью.

ID: `REQ-76-4`
Источник: repo:docs/jms-spec/61-java-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#purpose

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 13, 13.1; Jakarta Connectors и Enterprise Beans по применимости.

#### Scenario: MdbXaActivation

- **WHEN** контейнер развёртывает RAR, активирует queue MDB и durable topic MDB, вводит сбой prepared XA, затем деактивирует endpoint
- **THEN** конфигурация проверена до доставки, recovery возобновляет решение TM, после деактивации новые callbacks не приходят
- Test: `EeContractTest.MdbXaActivation`
