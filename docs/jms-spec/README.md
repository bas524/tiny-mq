# Jakarta Messaging в tiny-mq

Класс K2. Цель выпуска и границы профилей описаны в [INT-01](../../requirements/intents/INT-01-jakarta-messaging.md).
Нормативная редакция — [Jakarta Messaging 3.1 Final Release](https://jakarta.ee/specifications/messaging/3.1/),
включая [текст](https://jakarta.ee/specifications/messaging/3.1/jakarta-messaging-spec-3.1.html)
и [Javadoc 3.1](https://jakarta.ee/specifications/platform/10/apidocs/jakarta/jms/package-summary.html).

[Очередь и статусы GitHub](https://github.com/users/bas524/projects/2) · [Как читать и менять SDD](../../openspec/README.md#единый-контракт) · [Принятое поведение](../../openspec/README.md#возможности-по-объектной-модели-не-по-доработкам)

## Карта покрытия

| Раздел Jakarta Messaging 3.1 или расширение проекта | Принятые факты и открытые изменения |
|---|---|
| 3, 7 · Сообщения, типы, заголовки | [70 · контракт сообщения](../../openspec/specs/jakarta-message-contract/spec.md) |
| 4, 8 · Назначения, подписки, просмотр, выборка | [71 · назначения](../../openspec/specs/jakarta-destinations/spec.md) |
| 6–10 · Сессии, send/receive, ack, транзакции | [72-1 · заголовки](../../openspec/specs/jakarta-message-contract/spec.md), [72-2 · соединение](../../openspec/specs/connection/spec.md), [72-3,4,6,8 · доставка](../../openspec/specs/jakarta-session-delivery/spec.md), [72-5,7 · повтор и восстановление](../../openspec/specs/message-redelivery/spec.md) |
| §1.1.4 · Сетевое взаимодействие | [REQ-73-1 · согласование соединения](../../openspec/changes/73-jakarta-broker-transport/proposal.md) · [REQ-73-2 · принятые операции](../../openspec/specs/jakarta-broker-transport/spec.md) |
| 1–2, 5–10, 14–15 и приложение A · Java SE, JNDI, legacy API | 74, 77 |
| 11–13 · XA, сервер приложений, EE и Connectors | 75, 76, 77 |

## Открытые SDD в OpenSpec

| Область | Постановка | Критерии |
|---|---|---|
| Бюджет доставки | [72-delivery-budget](../../openspec/changes/72-delivery-budget/proposal.md) | [REQ-72-9](../../openspec/changes/72-delivery-budget/specs/jakarta-session-delivery/spec.md) |
| Безопасность, ресурсы, C++ и администрирование | [73-broker-extensions](../../openspec/changes/73-broker-extensions/proposal.md) | [REQ-73-3…7](../../openspec/changes/73-broker-extensions/specs/jakarta-broker-transport/spec.md) |
| SDK C++, Java, Go и Python × STOMP и Protobuf | [73-sdk-profiles](../../openspec/changes/73-sdk-profiles/proposal.md) | [REQ-73-8…13](../../openspec/changes/73-sdk-profiles/specs/sdk-profiles/spec.md) |
| Веб-консоль C++ | [73-web-console](../../openspec/changes/73-web-console/proposal.md) | [REQ-73-14…16](../../openspec/changes/73-web-console/specs/web-console/spec.md) |
| Java SE provider | [74-jakarta-java-se-provider](../../openspec/changes/74-jakarta-java-se-provider/proposal.md) | [REQ-74-1…7](../../openspec/changes/74-jakarta-java-se-provider/specs/jakarta-java-provider/spec.md) |
| XA и recovery | [75-jakarta-xa-recovery](../../openspec/changes/75-jakarta-xa-recovery/proposal.md) | [REQ-75-1…4](../../openspec/changes/75-jakarta-xa-recovery/specs/jakarta-xa-recovery/spec.md) |
| Jakarta EE | [76-jakarta-ee-integration](../../openspec/changes/76-jakarta-ee-integration/proposal.md) | [REQ-76-1…4](../../openspec/changes/76-jakarta-ee-integration/specs/jakarta-ee-integration/spec.md) |
| Проверка полноты и выпуск | [77-jakarta-conformance-release](../../openspec/changes/77-jakarta-conformance-release/proposal.md) | [REQ-77-1…8](../../openspec/changes/77-jakarta-conformance-release/specs/jakarta-conformance/spec.md) |
| Высокая доступность | [78-jakarta-high-availability](../../openspec/changes/78-jakarta-high-availability/proposal.md) | [REQ-78-1…4](../../openspec/changes/78-jakarta-high-availability/specs/jakarta-high-availability/spec.md) |

Сначала идут SDK и оба протокола, затем высокая доступность и отказоустойчивость.
TCK проверяет профиль Java. Межъязыковые сценарии проверяют совместимость SDK.
Функциональная приёмка доставки не закрывает [бюджет REQ-72-9](https://github.com/bas524/tiny-mq/issues/39).
Срезы изменений, ещё не перенесённые в факты, сверяй с [каталогом изменений](../../openspec/changes/).
Прежние [70](70-jakarta-message-contract.md), [71](71-jakarta-destinations.md),
[72](72-jakarta-delivery.md) и [73](73-jakarta-broker-transport.md) сохранены для воспроизводимости.
Исходные байты 73 проверяют REQ-73-1 и [изменение 82](../../openspec/changes/82-operator-local-snapshot-m28/proposal.md).
Новые редакции требований ведутся только в OpenSpec.

## Прежние постановки JMS 2.0

| Предшествующие постановки | Где продолжать |
|---|---|
| [10](10-message-headers.md), [11](11-object-message.md), [14](14-disable-msgid-timestamp.md), [30](30-selector-audit.md) | 70 |
| [25](25-no-local.md), [26](26-shared-consumers.md), [27](27-queue-browser.md), [31](31-request-reply.md) | 71 |
| [12](12-delivery-mode-priority-ttl.md), [13](13-delivery-delay.md), [20](20-message-listener.md), [21](21-completion-listener.md), [22](22-dups-ok-acknowledge.md), [23](23-recover.md), [24](24-redelivery-and-dlq.md), [28](28-receive-no-wait.md), [33](33-mixed-ack-modes.md), [44](44-message-expiration-sweep.md), [45](45-priority-ordering.md), [46](46-persist-redelivery-state.md) | 72 |
| [40](40-wire-protocol.md), [41](41-authn-authz-tls.md), [42](42-flow-control.md), [43](43-admin-introspection.md), [50](50-protocol-choice.md), [60](60-cpp-client.md) | 73 |
| [01](01-connection-layer.md), [02](02-jmscontext.md), [03](03-client-id-and-lifecycle.md), [61](61-java-client.md) | 74 и 76 |
| [32](32-xa-transactions.md) | 75 |
