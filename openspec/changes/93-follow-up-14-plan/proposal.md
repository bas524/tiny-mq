# REQ-93-1: проверка независимого отключения ID и timestamp через Producer
Owner: Александр Бычук
Компонент: tiny-mq

## Problem
Требуется дополнить свидетельства существующего поведения без изменения продукта. Первичный источник repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-1, строки 18–20: «tiny-mq принимает каждую подсказку отключения независимо: с setDisableMessageID(true) ID равен null, с setDisableMessageTimestamp(true) timestamp равен 0». DisableHeadersTest покрывает значения по умолчанию и каждое отключение отдельно, но не все четыре сочетания и повторное включение на том же Producer. В представленном C++ API отключённый ID выражается пустой строкой messageId.

## Outcome
Проверить четыре комбинации отключения ID и timestamp через настоящий Producer с повторным включением на том же экземпляре при обычной отправке и commit с persistent и non-persistent сообщениями. DisableHeadersTest проверяет только значения по умолчанию и два отдельных отключения. CrossLanguageEnvelope перебирает комбинации непосредственно через prepareForJakartaSend, обходя настройки Producer. Продукт не менять.

## Constraints
Existing requirement and accepted ADR only.

## Success criteria
REQ-93-1: DisableHeadersTest.FollowUp14_plan; обязательные cpp-проверки и НФТ сохраняют блокирующее действие.

## Cancellation criteria
Новый смысл, конфликт ADR, отсутствие полномочий или расширение области требуют решения владельца до зависимой работы.

## Expected effect
Проверить четыре комбинации отключения ID и timestamp через настоящий Producer с повторным включением на том же экземпляре при обычной отправке и commit с persistent и non-persistent сообщениями. DisableHeadersTest проверяет только значения по умолчанию и два отдельных отключения. CrossLanguageEnvelope перебирает комбинации непосредственно через prepareForJakartaSend, обходя настройки Producer. Продукт не менять.
