# Проектирование

## Architecture
Сохраняется действующая архитектура: брокер обрабатывает ObjectMessage как непрозрачные сериализованные байты body и подсказку className, а сериализация объектов остаётся ответственностью клиента. ObjectMessage хранит эти значения по значению, предоставляет setBody и создаёт копию через copy. Изменение ограничено tests/ObjectMessageTest.cpp. Инвариант ADR-0008 о синхронности jmsHeaders и _cachedStorageBytes сохраняется; продуктовые заголовки, кэш и формат хранения не изменяются.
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
| ObjectMessage | type | Сообщение с непрозрачными body и className, доставляемая копия которого проверяется. |
| ObjectMessage::setBody | method | Заменяет body и className исходного сообщения после завершения отправки. |
| ObjectMessage::copy | method | Существующий механизм копирования значения ObjectMessage. |
| Message::Reliability | type | Задаёт два проверяемых режима: PERSISTENT и NOT_PERSISTENT. |
| Session::commit | method | Граница завершения транзакционной отправки перед мутацией исходного сообщения. |
| ObjectMessageTest.FollowUp11_plan | test-suite | Критерий сохранения body и className и независимости доставленной копии в четырёх сочетаниях. |
| CurrentTestSuiteStorageDir и RemoveTestStorageDir | method | Существующие средства изоляции и очистки тестового хранилища. |

## Закреплённые источники
openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:47-56

arch/0008-header-and-cached-bytes-invariant.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:40-64

server/src/message/Message.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:191-193

server/src/message/ObjectMessage.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:2-4

server/src/message/ObjectMessage.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:13-16

server/src/message/ObjectMessage.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:26-42

server/src/message/ObjectMessage.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:20-30

server/src/message/ObjectMessage.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:54-65

server/src/session/Session.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:27-39

server/src/session/Session.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:98-104

tests/ObjectMessageTest.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-72

tests/ObjectMessageTest.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-27

tests/TestHelper.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-29

## Остаточные риски
Предоставленные фрагменты не содержат результатов запуска, поэтому исходный PASS пока не подтверждён. Проверка не устанавливает поведение мутации между send и commit, восстановления после перезапуска или Java-сериализации объектов. Эти сценарии выходят за утверждённый результат. Сохранность body и className сама по себе не доказывает синхронность всех заголовков и кэшированных байтов по ADR-0008.
