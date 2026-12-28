# Задача сопровождения

## ADDED Requirements

### Requirement: REQ-93-1: проверка независимого отключения ID и timestamp через Producer
Проверка MUST подтвердить принятое поведение. Проверить четыре комбинации отключения ID и timestamp через настоящий Producer с повторным включением на том же экземпляре при обычной отправке и commit с persistent и non-persistent сообщениями. DisableHeadersTest проверяет только значения по умолчанию и два отдельных отключения. CrossLanguageEnvelope перебирает комбинации непосредственно через prepareForJakartaSend, обходя настройки Producer. Продукт не менять.

ID: `REQ-93-1`
Источник: repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-1

#### Scenario: FollowUp14_plan

- **WHEN** В критерии DisableHeadersTest.FollowUp14_plan настоящий Producer последовательно используется с четырьмя сочетаниями setDisableMessageID и setDisableMessageTimestamp, включая переход от отключения к повторному включению на том же экземпляре. Покрываются обычная отправка и отправка в SESSION_TRANSACTED с последующим commit, каждая с persistent и non-persistent сообщениями. Проверка выполняется через отправку и получение сообщения, без прямого вызова prepareForJakartaSend.
- **THEN** Для каждого сочетания полученное сообщение независимо отражает обе настройки: отключённый ID пуст, включённый ID непуст и имеет префикс ID:; отключённый timestamp равен 0, включённый timestamp больше 0. Повторное включение восстанавливает назначение соответствующего заголовка тем же Producer. После commit проверяются полученные сообщения транзакционной отправки. Ожидается исходный PASS существующего поведения; поведенческие исправления продукта в эту работу не входят.
- Test: `DisableHeadersTest.FollowUp14_plan`
