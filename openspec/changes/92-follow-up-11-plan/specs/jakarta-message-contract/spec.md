# Задача сопровождения

## ADDED Requirements

### Requirement: Проверка снимка ObjectMessage после send и commit
Проверка MUST подтвердить принятое поведение. Проверить сохранение непрозрачных body и className ObjectMessage и независимость доставленной копии от мутации исходного сообщения после send для обычной отправки и commit в обоих режимах persistence. ObjectMessageTest содержит только обычную persistent-доставку. MessageContractTest.BodyRoundTrip проверяет сериализацию ObjectMessage, а мутации проверяет на TextMessage. Продукт не менять.

ID: `REQ-92-1`
Источник: repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-2

#### Scenario: FollowUp11_plan

- **WHEN** В ObjectMessageTest.FollowUp11_plan проверяются четыре сочетания: обычная отправка и транзакционная отправка с commit, каждое с PERSISTENT и NOT_PERSISTENT. Исходное сообщение содержит непустые непрозрачные body и className. Для обычной отправки исходное сообщение изменяется через setBody после завершения send; для транзакционной отправки — после завершения commit. Затем принимается доставленный экземпляр. Используется существующая изоляция хранилища тестового набора.
- **THEN** Во всех четырёх сочетаниях доставленный экземпляр имеет тип OBJECT_MESSAGE и сохраняет исходные body и className, несмотря на замену обоих значений в исходном сообщении. Критерий приёмки — ObjectMessageTest.FollowUp11_plan. Это покрытие принятого поведения: исходный PASS должен быть подтверждён на неизменённом продукте; поведенческое исправление и изменение ожидаемой семантики в эту работу не входят.
- Test: `ObjectMessageTest.FollowUp11_plan`
