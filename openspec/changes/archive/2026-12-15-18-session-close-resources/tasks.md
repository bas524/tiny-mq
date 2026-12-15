# Исполнение M-18

## Autonomy Level

R2 в изолированной копии. Доверенная подготовка и решения о результате
идут через штатные рубежи Owner.

## Stop-conditions

В Native Runtime решение business открывает Critic. После успешной
критики решение architecture открывает автора на чистой красной базе
профиля `cpp`. После штатных проверок решение acceptance относится
к готовому результату. Это рубежи Native Runtime. Факт согласования каждого решения
записывается только в журнале M-18 после регистрации карточки.
Закреплённый `proposal.md` v0.5 служит источником поручения Owner.
Текущую редакцию комплекта определяет `.openspec.yaml`.

До запуска автора независимый тестовый агент проверяет прежний
`DeliveryContractTest.SessionCloseReleasesOwnedResources` и добавляет
`DeliveryContractTest.ConnectionCloseRetainsListenerOwnedResources`
в тот же `tests/DeliveryContractTest.cpp`. Первый даёт поведенческий
red на неизменном `Session.cpp` по удержанию объектов, второй
фиксирует прежний срок владения при закрытии Connection.
Приватную ёмкость и ветвь первой ошибки teardown проверяет Reviewer по
[ручному критерию](specs/connection/spec.md#scenario-sessionclose-releases-staged-send-capacity).
Приватные буфер и блокировки проверяются по времени жизни локальных
владельцев и областям мьютексов. Для отказов teardown нет целевой
инъекции в защищённом тесте. Новые хуки не нужны.
Постановка, тесты и сборка защищены от записи автора.

[Правило выбора контейнеров](../../../../PROJECT.md#ассоциативные-контейнеры-c)
уже действует. Оно задаёт выбор для ассоциативного поиска по ключу
и не требует менять вектор владения сессиями, где важен порядок
обхода. PROJECT исключён из области правок автора. До приёмки должны
пройти [NFR-критерий REQ-72-2](specs/connection/spec.md#scenario-sessionclose-hot-path-budget)
и обычный CI. Если для гарантированного release или сохранения
владения понадобятся правки за пределами `Session.cpp`, в том числе
в `TransactionBuffer.cpp`, остановить работу автора до решения Owner
по области изменения.

## Evidence

Журнал M-18 хранит команду, SHA, конфигурацию и исход red. Первичная красная
сборка привязана к `ed0ae165696ddfed680b67d4f29542e1b3017947`,
защищённый тест — к blob `868a9477a4617f773623e0efe25490ec4933719a`.
После точечного дополнения фиксируются SHA теста и новый red. Далее сохраняются обычный C++ прогон и независимые Reviewer,
Conformance и Security с ASan, включая действующие
`DeliveryContractTest.ReceiveLifecycle`, `ListenerModeMatrix` и
`AsyncSendBarriers`, а также `WireContractTest`. Откат незавершённой
транзакции, включая невидимость отправки, проверяет существующий
`DeliveryContractTest.AtomicConsumeAndSend` по REQ-72-6. Запись
Reviewer фиксирует свидетельства по [ручному критерию](specs/connection/spec.md#scenario-sessionclose-releases-staged-send-capacity).
NFR-логи со сборками и сырыми сериями сохраняются в том же журнале.

## Scope

```json
[
  "server/src/session/Session.cpp"
]
```

## Work

- [ ] Зафиксировать постановку и подготовить защищённый поведенческий red.
- [ ] Реализовать освобождение и пройти независимые проверки.

## Results

```json
{"status":"draft","code_head":"ed0ae165696ddfed680b67d4f29542e1b3017947","evidence":["handoffs/current/18/logs/red-build.log","handoffs/current/18/logs/red-test.log"]}
```

## Owner decisions

```json
[{"kind":"business","status":"pending","source":null,"subject":"Допуск M-18 v0.5 по согласованной узкой области session close."}]
```
