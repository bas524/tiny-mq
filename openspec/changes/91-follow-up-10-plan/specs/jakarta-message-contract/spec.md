# Задача сопровождения

## ADDED Requirements

### Requirement: Покрытие сохранения пользовательских заголовков при send и commit
Проверка MUST подтвердить принятое поведение. Проверить сохранение пользовательских correlation ID, replyTo и type при обычной отправке и commit для persistent и non-persistent сообщений. Существующий MessageHeadersTest проверяет сериализацию, V03DeliveryAndTransaction проверяет correlation ID, но не replyTo и type. Добавить регрессионное покрытие принятого поведения без изменения продукта.

ID: `REQ-91-1`
Источник: repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-1

#### Scenario: FollowUp10_plan

- **WHEN** В MessageContractTest.FollowUp10_plan сообщение с заданными пользовательскими correlation ID, replyTo и type отправляется через существующий API Producer::send. Проверяются четыре сочетания: persistent и non-persistent сообщения в сессиях AUTO_ACKNOWLEDGE и SESSION_TRANSACTED. В транзакционной сессии перед получением выполняется commit. Для хранилища используются существующие средства изоляции и очистки TestHelper.
- **THEN** Во всех четырёх сочетаниях полученное сообщение существует, а его correlation ID, replyTo и type равны значениям отправленного сообщения. Проверка дополняет существующее покрытие V03DeliveryAndTransaction и подтверждает уже принятое поведение, включая persistent путь, указанный исходным сценарием как проходящий через запись v03. Критерий приёмки — MessageContractTest.FollowUp10_plan; изменение требований, архитектуры и продуктового кода не требуется.
- Test: `MessageContractTest.FollowUp10_plan`
