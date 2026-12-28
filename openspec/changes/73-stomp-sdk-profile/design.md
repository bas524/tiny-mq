# Проектирование профиля SDK STOMP
Version: 0.2
Review Date: 2026-12-28

## Architecture
Дельта проверяет принятый REQ-73-2, сохраняя WireConnection, STOMP 1.2, operations-v1 и TMQ1. ADR-0001 сохраняет второй data plane Protobuf вне этого среза; ADR-0011 сохраняет один служебный SUBSCRIBE и SEND команд, отдельные результаты MESSAGE. Существующий сетевой слой не дублируется. Единственный действующий источник байтов, аргументов, лимитов и ошибок — [принятая таблица](../archive/2026-12-13-73-2-network-operations/design.md#байтовая-таблица-operations-v1). Ниже пользовательская проекция, а не новый wire-контракт.

REQ-73-9 в [73-sdk-profiles](../73-sdk-profiles/specs/sdk-profiles/spec.md#requirement-общая-семантика-операций-и-типов) остаётся владельцем общей семантики SDK. Здесь нет второго определения ID, публичных SDK API, новых настроек тайм-аута, потоков callbacks или гарантий повторного выполнения. Реализованные SDK не заявляются: тестовый peer проверяет транспорт независимо от будущих библиотек.

### Применимые пункты ADR-0011
Точные цитаты принятой редакции `repo:arch/0011-stomp-operations-profile.md@12f7994a9c44fceb9ee6627197b877fc4cca25e3#решение` (переносы сохранены):

```text
Для REQ-73-2 использовать согласуемый профиль `operations-v1` поверх
STOMP 1.2. Клиент ставит одну служебную подписку и передаёт прикладные
команды через служебный SEND.
```

```text
RECEIPT для обработки кадра и передаёт исход в отдельном служебном
MESSAGE. Для прикладного конверта используется TMQ1.
```

```text
REQ-73-1. План protobuf в ADR-0001 сохраняется. Транспортные кодеки
используют общие Connection и Session ядра через границу WireConnection.
```

Применение ограничено воспроизведением существующего согласования, служебного маршрута и конверта, без изменения указанных решений.

### Матрица операций
Во всех строках итог определяется коррелированным терминальным MESSAGE, а не RECEIPT. Аргументы и конкретные результаты читаются из принятой байтовой таблицы, без копирования схемы.

| Потребность SDK | Действительные команды operations-v1 | Смысл и ограничения |
|---|---|---|
| Доставка start/stop, идентичность | CONNECTION_START, CONNECTION_STOP, CLIENT_ID_SET | Stop запрещает новый claim, не закрывает TCP; ID устанавливается один раз в разрешённом окне |
| Жизненный цикл сессии | SESSION_OPEN, SESSION_CLOSE | Режим auto/client/individual/dups-ok/transacted; handle принадлежит соединению |
| Назначение и temporary | DESTINATION_OPEN, DESTINATION_RESOLVE, DESTINATION_CLOSE, DESTINATION_DELETE | URI и права владельца по принятой таблице |
| Queue/topic, selector, durable/shared | SUBSCRIBE, SUBSCRIPTION_CLOSE, UNSUBSCRIBE | Это имена прикладных операций внутри служебного SEND, не новые нативные STOMP-команды |
| Отправка и её завершение | SEND | ok означает результат ядра; в transacted только staging, не commit и не обработку получателем |
| Получение и асинхронная обёртка | RECEIVE | Одна явная неблокирующая попытка, 0 либо 1; при 1 MESSAGE доставки между RECEIPT и терминальным MESSAGE. SDK может оборачивать эту последовательность в callback, не объявляя серверную push-доставку |
| Подтверждение, recover | ACK_SESSION, ACK_DELIVERY, RECOVER | Режимы и токены по принятой ACK-матрице; receipt SEND не является ACK доставки |
| Локальная транзакция | COMMIT, ROLLBACK | COMMIT завершает staged send/ack по ядру; потерянный ответ не доказывает rollback |
| Просмотр без claim | BROWSE_OPEN, BROWSE_NEXT, BROWSE_CLOSE | Ограниченный снимок, 0/1 у NEXT; не RECEIVE и не доставка |

Request/reply выражается SEND/RECEIVE и переносом JMSReplyTo/correlation; отдельной wire-команды нет. Типы и свойства передаются TMQ1; ObjectMessage не становится переносимой Java-сериализацией между языками.

### Согласование, порядок, ошибки
После CONNECTED с framing-v1,operations-v1 клиент устанавливает служебную подписку и ждёт её RECEIPT, затем посылает команды. Без согласованного профиля SEND/SUBSCRIBE дают ERROR unsupported-command. Несовместимая обязательная capability даёт ERROR capability. В закрытом множестве operations-v1 неизвестное имя операции даёт коррелированный invalid-argument, а не выдуманный новый код unsupported. Неприменимость SDK-функции должна документироваться будущим SDK, здесь проверяется существующий wire-отказ.

Тестовый peer различает receipt-id, x-tinymq-command-id и сессию, MESSAGE доставки с x-tinymq-ack и терминальный MESSAGE с x-tinymq-result. До терминального результата callback завершения операции не обоснован; доставка RECEIVE не является SEND completion. На TCP один допуск; busy второй команды может предшествовать результату первой, поэтому глобальный FIFO результатов не обещается. thread-affinity и конкретные API callbacks относятся к отдельным SDK-срезам. В auto сетевая доставка удерживает claim как individual: клиент посылает ACK_DELIVERY после успешного получения приложением либо возврата обработчика; запись MESSAGE в TCP сама claim не снимает. Это правило принятой таблицы, а не новая гарантия SDK.

Классы ok/busy/invalid-handle/invalid-argument/limit/failed/unknown сохраняются. Ошибки кадрирования дают ERROR/закрытие по принятому профилю. Только доказанный busy допускает повтор с новым ID по существующим условиям. Потеря терминального результата после передачи команды даёт unknown даже после RECEIPT; будущая асинхронная обёртка должна сообщить этот неизвестный исход вместо успешного завершения, без назначения нового callback API в данном срезе; ID не обеспечивает дедупликацию. Автоповтор SEND/COMMIT без гарантии запрещён. Тесты обрыва проверяют фактическое состояние, а не выводят его из наличия квитанции.

### Источники существующего тестового peer
Все ссылки этого подраздела относятся к закреплённой редакции `12f7994a9c44fceb9ee6627197b877fc4cca25e3`, а не к будущей реализации SDK. В `tests/WireContractTest.cpp` уже реализованы: `frame` (79–84), `handshake` (86–89); TCP-помощники `connectPeer` (113–124), `writePeer` (126–139), `readPeer` (141–159); константы `operationsCaps`, `service`, `serviceId`, `mediaType` (1571–1575); конверт `tmq` (1620–1628); чтение `OperationsPeer::read` (1812–1843), `extract` (2034–2041), `through` (2043–2054), `readLine` (2056–2062); `operationLimits` (2077–2085). Это существующие средства формирования и проверки байтов, не новые интерфейсы и не разрешение использовать кодек брокера как ожидаемый результат.

Ожидание `ok` у вектора `start` следует из принятого lifecycle: `openspec/specs/connection/spec.md:22–24` требует начальное stopped и повторяемость start/stop. Принятая таблица `openspec/changes/archive/2026-12-13-73-2-network-operations/design.md:352` отображает CONNECTION_START/STOP на допуск доставки по REQ-72-2. CONNECTED означает согласование транспорта, а не активную доставку: `server/src/transport/StompConnection.cpp:799–801` создаёт Connection, её исходное `_started=false` задано в `server/src/session/Connection.h:75`; служебный SUBSCRIBE (`StompConnection.cpp:827–837`) не вызывает start. Сам CONNECTION_START вызывает `Connection::start()` (`StompConnection.cpp:585–589`), а реализация `server/src/session/Connection.cpp:39–49` разрешает повторный start открытого соединения. Поэтому в описанной последовательности первый start переводит stopped в started; даже предположение об уже активной доставке не делает повторный start ошибкой. Это обоснование существующего ожидания, без изменения запроса, результата или требований.

### Публичные векторы
`tests/fixtures/stomp-operations-v1.tsv` — UTF-8 TSV, заголовок из семи колонок: `id`, `kind`, `request_hex`, `expected_command`, `expected_detail`, `expected_body_hex`, `expected_capabilities` (разделитель TAB). id уникален; `-` обозначает отсутствие применимого значения, не произвольный ответ. request_hex задаёт полный входной кадр, expected_body_hex — точные байты ожидаемого тела TMQ1, ASCII hex по две цифры на октет. expected_command задаёт CONNECTED, ERROR либо MESSAGE, expected_detail — точный класс результата/ошибки, expected_capabilities — точную строку возможностей, когда она применима. Допустимые kind: negotiate, plain, glued, operation; интерпретацию строки фиксирует защищённый тест, без исполнения команд из fixture. glued проверяет склейку разрешённого кадра с heartbeat, не обещая одновременный допуск двух команд. Строки комментариев начинаются с #. Это формат тестовых данных, не новые wire-поля.

Тестовый автор публикует положительные и отрицательные кадры согласования и существующих операций, включая unknown operation и повреждённый TMQ1. Проверки читают TSV стандартной библиотекой, без новой зависимости. Статические тела сравниваются побайтно, включая NUL и длины; входные кадры подаются фрагментированно, а последовательность команд также склеивается. Несуществующий файл, пустая выборка, повтор id, неверное число колонок, неизвестный kind или неверный hex означают отказ, без пропуска строки.

### Воспроизведение TSV без C++
Файл содержит 13 записей в порядке `plain`, `framing`, `operations`, `dependency`, `missing-dependency`, `unknown-capability`, `plain-send`, `plain-subscribe`, `start`, `unsupported`, `session`, `truncated`, `stop`. Строка заголовка колонок начинается с # и пропускается как комментарий. Прочитать файл полностью (не более 65 536 байт), потребовать конечный LF, семь непустых колонок и точный перечень уникальных ID; `-` — буквальный признак отсутствия применимого значения. Декодировать request_hex попарно в октеты, включая последний NUL; TCP-пакет не является границей кадра. Ответ читать по STOMP: команда/заголовки до пустой строки, затем content-length байтов при наличии длины и завершающий NUL; иначе до NUL. Пустые LF heartbeat между кадрами пропускаются.

Для каждого из первых шести векторов `negotiate` открыть отдельное свежее TCP-соединение к тестовому брокеру; предварительный CONNECT не нужен: его полный кадр уже в request_hex. Разделить запрос пополам и записать обе части последовательно. Проверить expected_command, заголовок message против expected_detail (при `-` он отсутствует), x-tinymq-capabilities против expected_capabilities (при `-` он отсутствует), пустое тело; CONNECTED дополнительно имеет version:1.2 и heart-beat:0,0. После ERROR дождаться EOF. Это проверяет optional/required capabilities, включая отсутствие зависимости framing-v1.

Для каждого `plain` открыть отдельное свежее TCP, сначала отправить ровно `CONNECT\naccept-version:1.2\nhost:localhost\n\n\0` (\n = LF, \0 = один NUL), дождаться CONNECTED. Возможности не предлагать, служебный SUBSCRIBE не устанавливать. Затем отправить request_hex двумя половинами, проверить ERROR unsupported-command с пустым телом и EOF. plain-send и plain-subscribe не разделяют сокет.

Для последних пяти записей `glued`/`operation` используется одно отдельное соединение. Перед ними выполнить единожды:

1. Отправить `CONNECT\naccept-version:1.2\nhost:localhost\nx-tinymq-capabilities:framing-v1,operations-v1\nx-tinymq-required-capabilities:operations-v1\n\n\0`. Дождаться полного CONNECTED и точного x-tinymq-capabilities:framing-v1,operations-v1.
2. Отправить `SUBSCRIBE\ndestination:/_tinymq/operations-v1/results\nid:operations-v1-results\nack:auto\nreceipt:subscribe\n\n\0`. Дождаться RECEIPT с receipt-id:subscribe и пустым телом. При отсутствии обязательного профиля тест завершается отказом, а не пропуском.
3. Последовательно отправлять start, unsupported, session, truncated, stop, каждый раз полностью проверяя пару ответов до следующего запроса. Входной receipt равен ID строки: это уникальный ID команды на данном TCP, не повторяемый и не равный служебному subscribe. Для start (`glued`) сначала записать один октет запроса, затем весь остаток request_hex и один дополнительный LF **после завершающего NUL**. Это единственное добавление heartbeat; к unsupported или другим строкам его не добавлять. Остальные четыре запроса записать двумя половинами, без дополнительных кадров.
4. Первый ответ — RECEIPT, receipt-id равен ID строки, тело пустое, x-tinymq-result и x-tinymq-ack отсутствуют. Второй — MESSAGE, x-tinymq-command-id равен тому же ID, x-tinymq-result равен expected_detail; destination:/_tinymq/operations-v1/results, subscription:operations-v1-results, content-type:application/vnd.tinymq.operations-v1, content-length равен фактической длине тела. Стандартный ack и x-tinymq-ack отсутствуют. message-id непустой и не повторяется среди MESSAGE данного соединения. Тело побайтно равно expected_body_hex: `544d51310000`, шесть октетов пустой записи TMQ1. expected_capabilities для этих строк равен `-`: колонка неприменима к терминальному MESSAGE.
5. Только успешный SESSION_OPEN строки session имеет непустой x-tinymq-session; он выдаётся сервером динамически и не сравнивается с фиксированным числом. Остальные четыре результата не имеют этого заголовка. Текущий новый тест проверяет непустоту, а грамматику/владение handle и доставку проверяют сохранённые OperationsEncoding, SessionAndReceiptIsolation и NetworkOperationMatrix. Ни один из последующих запросов данного TSV не требует session handle: truncated содержит невалидное тело SESSION_OPEN, stop относится к соединению. Нельзя подставлять выданный handle в статические запросы или маскировать им command/result. После stop закрыть соединение.

Точный порядок RECEIPT/доставки/терминального результата при RECEIVE, SEND/ACK/COMMIT, отсутствие слепого повтора при unknown и постоянство данных проверяют сохранённые сценарии REQ-73-2, а не эти 13 строк. Векторы не являются доказательством реализации SDK или обработки callbacks. Свободный фактический ответ не превращается в собственное ожидаемое значение.

## Entity inventory
| Сущность | Kind | Роль |
|---|---|---|
| WireConnection | type | Существующая граница, без изменения |
| operations-v1 / TMQ1 | concept | Принятый прикладной профиль и конверт |
| WireContractTest.SdkPublishedVectors | test-suite | Публичные векторы и отрицательные входы |
| tests/fixtures/stomp-operations-v1.tsv | concept | Общие языконезависимые входы/ожидания |

## Rollback
Убрать только новые тесты и векторы; принятые требования, транспорт и исторические свидетельства сохраняются. Не переписывать архивный пакет.

### Закреплённые источники

- repo:requirements/intents/INT-01-jakarta-messaging.md@12f7994a9c44fceb9ee6627197b877fc4cca25e3#ограничения — строки 28–41.
- repo:openspec/specs/jakarta-broker-transport/spec.md@12f7994a9c44fceb9ee6627197b877fc4cca25e3#requirement-сетевые-команды-и-итог-операции — полное принятое REQ-73-2 и сценарии.
- repo:openspec/changes/archive/2026-12-13-73-2-network-operations/design.md@12f7994a9c44fceb9ee6627197b877fc4cca25e3#байтовая-таблица-operations-v1 — строки 94–140, 175–510, 720–738.
- repo:openspec/changes/73-sdk-profiles/specs/sdk-profiles/spec.md@12f7994a9c44fceb9ee6627197b877fc4cca25e3#requirement-общая-семантика-операций-и-типов — строки 14–23.
- repo:arch/0001-wire-protocol-protobuf.md@12f7994a9c44fceb9ee6627197b877fc4cca25e3#решение
- repo:arch/0011-stomp-operations-profile.md@12f7994a9c44fceb9ee6627197b877fc4cca25e3#решение — строки 18–30; последствия 44–49.
- repo:server/src/transport/WireConnection.h@12f7994a9c44fceb9ee6627197b877fc4cca25e3 — граница событий.
- repo:tests/WireContractTest.cpp@12f7994a9c44fceb9ee6627197b877fc4cca25e3 — OperationsCapability 2158, OperationsEncoding 2322, NetworkOperationMatrix 2578, CommitReplyLost 3366, SendAndAckReplyLost 3387.

### Остаточные риски
PASS транспортного peer не доказывает реализации SDK, thread-affinity или межъязыкового API. Это будущие SDK-проверки. Если исходный транспорт противоречит принятому профилю, данный test_only срез фиксирует дефект и останавливается, не расширяя область реализации.
