# Проектирование

## Architecture
Сохраняется действующий путь Producer::send → Producer::dispatch: обычная отправка вызывает Destination::save, транзакционная передаёт копию сообщения в буфер транзакции. Пользовательские заголовки представлены полями Message::Headers и методами доступа к correlation ID и type. ADR-0008 требует: «Два представления заголовков всегда синхронны. Любая правка поля `jmsHeaders` после сериализации обязана сопровождаться правкой `_cachedStorageBytes`». Producer::dispatch уже сбрасывает кэш после назначения заголовков провайдера. Изменяется только tests/MessageContractTest.cpp; server/src/session/Producer.cpp служит контекстом существующего поведения.
arch/0008-header-and-cached-bytes-invariant.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8
**Два представления заголовков всегда синхронны. Любая правка поля `jmsHeaders`
после сериализации обязана сопровождаться правкой `_cachedStorageBytes`.**

Практически:

1. Правишь поле заголовка — сразу же обнови кэш соответствующим `patch*`-методом
   `Message` (сегодня это `patchCachedDeliveryTime`; при появлении новых
   изменяемых заголовков заводятся такие же парные методы).
2. Присваиваешь `_cachedStorageBytes` — убедись, что заголовки уже приведены к
   финальному виду, либо синхронизируй кэш сразу после (как сделано в
   `Destination::replayFromStorage`). Порядок «сначала кэш, потом заголовок» —
   источник дефекта №3.
3. Синхронизация безусловна, даже когда ничего не менялось: вызов с текущим
   значением — дешёвый no-op, а рассуждение «здесь заголовок точно не трогали»
   ломается при следующей правке кода.
4. Альтернатива синхронизации — сбросить кэш (`_cachedStorageBytes.clear()`),
   заставив `recv` перечитать из хранилища. Корректно, но платит походом на диск;
   выбирать осознанно.

Проверка — пункт чек-листа ревью (Standard 13): при любой правке `jmsHeaders`
вне `fromBytes` ревьюер обязан убедиться, что кэш синхронизирован, и что тест
покрывает **персистентный** случай — на непересистентном сообщении дефект не
проявляется вовсе.

## Rollback
Откатить изолированную реализацию, сохранив исходные свидетельства и принятые контракты.

## Entity inventory
| Сущность | Kind | Роль |
|---|---|---|
| Message::Headers | type | Представление пользовательских заголовков сообщения |
| JMSCorrelationID, JMSReplyTo, JMSType | header | Значения, сохранение которых проверяется после доставки |
| Message::_cachedStorageBytes | storage-field | Кэш сериализованного сообщения, связанный инвариантом ADR-0008 с заголовками |
| Producer::send | method | Существующий вход отправки сообщения |
| Producer::dispatch | method | Общий путь обычной и транзакционной отправки |
| Session::commit | method | Публикация транзакционной отправки перед получением |
| MessageContractTest.V03DeliveryAndTransaction | test-suite | Существующее покрытие четырёх сочетаний режима сессии и персистентности |
| MessageContractTest.FollowUp10_plan | test-suite | Критерий сохранения трёх пользовательских заголовков |
| CurrentTestSuiteStorageDir и RemoveTestStorageDir | method | Изоляция и очистка тестового хранилища |

## Закреплённые источники
openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:10-25

openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:41-45

arch/0008-header-and-cached-bytes-invariant.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:40-64

server/src/message/Message.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:196-220

server/src/session/Producer.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:99-127

server/src/session/Session.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:100-104

tests/MessageContractTest.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-464

tests/TestHelper.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-29

## Остаточные риски
Предоставленные фрагменты позволяют определить регрессионный сценарий, но не содержат результата его выполнения. Исходный PASS необходимо подтвердить проверкой; если сценарий обнаружит несохранение заголовков, исправление продукта выходит за границы этой работы. Проверка доставки подтверждает наблюдаемые значения заголовков и не является отдельной проверкой внутреннего формата записи или восстановления после рестарта.

## Technical corrections 0.2
- Q1 repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-1 — Принятый источник уже включает v03 для persistent; вопрос Critic не создаёт нового выбора области. Свидетельства реализации на базе 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8: server/src/message/Message.cpp:138–174 показывает условие extended и выбор v03; server/src/routing/Destination.cpp:552–558 и 588–620 показывает сериализацию persistent копии; server/src/session/Producer.cpp:99–127 показывает обычную и транзакционную ветви. Диагностика Q1 фиксирует True: 0, False: 2 на Message.cpp:174. Test Author следует дополнить существующий FollowUp10\_plan достижимым по закреплённой реализации расширенным представлением и проверкой сохранения correlation ID, replyTo и type после persistent send и commit, сохранив исходные случаи; это покрытие пути, а не отдельный контракт внутреннего формата.
  Quote: "- **WHEN** C++ отправляет persistent и non-persistent сообщения с расширенными заголовками обычной отправкой и через commit\n- **THEN** доставленные сообщения сохраняют заголовки и значения расширенного конверта, включая путь через запись v03 для persistent"
- Q2 repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-1 — Существующее утверждение равенства режима доставки подтверждает уже установленное сохранение JMSDeliveryMode в сценарии persistent/non-persistent. Перечисление трёх пользовательских заголовков в критерии не отменяет это закреплённое правило. Сохранение утверждения не требует правки THEN; утверждение не заменяет недостающее покрытие v03 из Q1.
  Quote: "Конверт SHALL сохранить пользовательские `JMSCorrelationID`, `JMSReplyTo`, `JMSType` и\nзначения `JMSDestination`, `JMSDeliveryMode`, `JMSExpiration`, `JMSDeliveryTime`,\n`JMSPriority`, `JMSMessageID`, `JMSTimestamp`, рассчитанные провайдером."
