## ADDED Requirements

### Requirement: Полнота карты

Релиз SHALL иметь отчёт по каждому нормативному положению и обязательному публичному методу, включая отдельную применимость Java SE, EE, XA и расширений, выбранные optional возможности и причину каждой отметки N/A. ID, SDD, тест, результат, версия обязательны для применимых положений. Для каждого из четырёх SDK C++, Java, Go и Python, с выбором STOMP или Protobuf, матрица указывает доступные операции, типы, гарантии и диапазон версий протокола.

ID: `REQ-77-1`
Источник: repo:tasks/M6-conformance-and-docs.md@27f35977fb299e736d6b46745bb8c0edc532d287#m6-5-p2-карта-соответствия-jms

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § гл. 1–13, Javadoc 3.1; гл. 14–15 и приложение A как примеры и история.

#### Scenario: NormativeCoverage

- **WHEN** проверка удаляет привязку одного MUST, добавляет пропущенный overload, ставит N/A без обоснования и убирает версию протокола у любого из четырёх SDK C++, Java, Go и Python
- **THEN** каждый дефект блокирует полноту отчёта, отчёт без пропусков проходит
- Test: `ReleaseConformanceTest.NormativeCoverage`

### Requirement: TCK и публичное заявление

Проект SHALL прогнать официальный Messaging 3.1 TCK и signature checks на кандидатах с подходящими профилями. Перед публикацией claims Owner проверяет итог, правила совместимости и редакции; собственный suite идёт отдельным свидетельством.

ID: `REQ-77-2`
Источник: repo:tasks/M6-conformance-and-docs.md@27f35977fb299e736d6b46745bb8c0edc532d287#m6-1-p1-jms-conformance-test-suite

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § страница выпуска 3.1 и TCK.

#### Scenario: TckAndCoverage

- **WHEN** чистая повторяемая среда запускает TCK и signature, один сбой и отсутствие артефакта проверяются в CI
- **THEN** результат проверяем независимо, неподтверждённый профиль не получает claim
- Test: `ReleaseConformanceTest.TckAndCoverage`

### Requirement: Сквозной сценарий Java SE

Сборка SHALL выполнить INT-01-SE на отдельных JVM и брокере через JNDI, с rollback, commit, offline durable и перезапуском после фиксации, записывая трассу каждого наблюдаемого эффекта.

ID: `REQ-77-3`
Источник: repo:tasks/M6-conformance-and-docs.md@27f35977fb299e736d6b46745bb8c0edc532d287#m6-2-p2-интеграционные-end-to-end-тесты

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 6.2.7, 8.3, 9.1, 15.10.

#### Scenario: JavaSeRecoveryRoundTrip

- **WHEN** один тест запускает два приложения, разрывает первую транзакцию и перезапускает брокер после второй
- **THEN** у rollback нет видимого выхода, вход повторно доставлен, подтверждённый выход получает durable consumer
- Test: `ReleaseConformanceTest.JavaSeRecoveryRoundTrip`

### Requirement: Сквозной сценарий Jakarta EE

Сборка SHALL выполнить INT-01-EE в выбранном контейнере с MDB, injected context, TM, independent RM и брокером, тестируя commit и rollback с recovery.

ID: `REQ-77-4`
Источник: repo:tasks/M6-conformance-and-docs.md@27f35977fb299e736d6b46745bb8c0edc532d287#m6-2-p2-интеграционные-end-to-end-тесты

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 11–13; §1.1.5.

#### Scenario: JakartaEeXaRecovery

- **WHEN** процесс брокера принудительно завершается после prepare и запускается повторно
- **THEN** fixture повторяет исходы XA без потери входа при rollback и без частичной фиксации при commit
- Test: `ReleaseConformanceTest.JakartaEeXaRecovery`

### Requirement: Манифест и проверяемый откат

Кандидат SHALL содержать инструкции запуска и миграции, матрицу версий, манифест артефактов и тест восстановления на последнем поддерживаемом формате. Для профиля HA манифест связывает результаты [SDD 78](../../../78-jakarta-high-availability/proposal.md) с заявленной топологией, пределами отказа и целями RTO/RPO. При downgrade сначала обрабатываются несовместимые данные и ветви XA по утверждённой процедуре.

ID: `REQ-77-5`
Источник: repo:tasks/M6-conformance-and-docs.md@27f35977fb299e736d6b46745bb8c0edc532d287#m6-4-p2-документация

Основание поведения — [Jakarta Messaging 3.1](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html), § 9.1; локальный релизный контракт.

#### Scenario: ReleaseManifestAndRestore

- **WHEN** сборка из чистого репозитория прогоняет Linux/macOS C++ проверки, Java/EE интеграцию,
  испытание HA, обновление и восстановление fixture storage
- **THEN** из манифеста воспроизводятся развёртывание, тесты, измерения при отказе и операция отката
  либо диагностированный запрет при несовместимом состоянии
- Test: `ReleaseConformanceTest.ReleaseManifestAndRestore`

### Requirement: Сквозное взаимодействие Java и C++

Сборка SHALL выполнить INT-01-INTEROP через отдельный брокер, стандартный Java API и нативный
сетевой клиент C++. Сквозная проверка подтверждает межъязыковой контракт и результаты приложения.

ID: `REQ-77-6`
Источник: repo:tasks/M6-conformance-and-docs.md@27f35977fb299e736d6b46745bb8c0edc532d287#m6-2-p2-интеграционные-end-to-end-тесты
Источник: repo:docs/jms-spec/60-cpp-client.md@27f35977fb299e736d6b46745bb8c0edc532d287#scope-split

#### Scenario: JavaAndCppRoundTrip

- **WHEN** Java-приложение посылает persistent-запрос с `JMSReplyTo` и типизированными свойствами,
  C++ процесс получает его по селектору, отправляет ответ, затем подтверждает запрос
- **THEN** Java получает ответ по адресу `JMSReplyTo` с `JMSCorrelationID`, равным `JMSMessageID` запроса.
  Проверяются значения и типы тела и свойств в обоих направлениях. Переоткрытый consumer
  с тем же селектором не получает подтверждённый запрос
- Test: `ReleaseConformanceTest.JavaAndCppRoundTrip`

### Requirement: Производительность выпуска

Кандидат SHALL укладываться в опубликованные цели для штатной и отказной нагрузки. Профиль задаёт
оборудование, топологию, объём сообщений, длительность, число клиентов, режимы persistence, ack и
транзакций. В отчёте есть throughput завершённых операций, p95/p99 сквозной задержки, CPU, пик
памяти, таймауты и ошибки. Во время переключения измеряется также длительность прерывания. Замеры
регрессии горячего пути сохраняют порог 5% CPU time/op и методику существующих SDD.

ID: `REQ-77-7`
Источник: repo:tasks/UNIFIED-PLAN.md@27f35977fb299e736d6b46745bb8c0edc532d287#сквозные-требования-на-всех-майлстонах
Источник: repo:tasks/M6-conformance-and-docs.md@27f35977fb299e736d6b46745bb8c0edc532d287#m6-3-p2-бенчмарки-сетевого-пути

#### Scenario: PerformanceProfile

- **WHEN** одинаковый набор нагрузок проходит на кандидате и принятой базе, а в отдельном прогоне
  под нагрузкой теряется один узел профиля HA
- **THEN** отчёт показывает соблюдение применимых абсолютных порогов, бюджета времени переключения
  и относительного порога горячего пути. Ошибки и таймауты учитываются при оценке результата
- Test: `ReleaseConformanceTest.PerformanceProfile`

### Requirement: Состав сторонних зависимостей поставки

Манифест SHALL указывать фактические прямые и транзитивные зависимости брокера, клиентов и
адаптеров по профилям поставки, включая статически связанные и встроенные библиотеки. Зависимости сборки,
тестов и бенчмарков отмечаются отдельно. Для каждой поставляемой сторонней библиотеки записываются
назначение, область применения и причина, по которой штатные средства платформы или уже
используемые компоненты не покрывают требования по корректности, скорости или переносимости.
Для нативных компонентов в первую очередь оценивается стандартная библиотека C++.

ID: `REQ-77-8`
Источник: repo:arch/0004-build-targets-layout.md@27f35977fb299e736d6b46745bb8c0edc532d287#решение

#### Scenario: DependencyFootprint

- **WHEN** артефакты собираются в профилях поставки с отключёнными тестами и бенчмарками,
  граф сборки, линковка и содержимое пакетов сверяются с инвентарём
- **THEN** все поставляемые зависимости учтены и обоснованы, инструменты тестов и бенчмарков
  отсутствуют в поставке, а минимальный заявленный компилятор собирает продукт
- Test: `ReleaseConformanceTest.DependencyFootprint`
