# Проектирование: 73 Открытые расширения сетевого брокера

## Architecture

Транспортное подключение владеет своими session/producer/consumer handles. Кодек проверяет frame до вызова брокера; capability negotiation выбирает совместимое отображение. Server dispatch передаёт операции в ядро с connection/session scope и различает транспортный receipt, брокерское подтверждение и итог транзакции.

### Persistence / wire implications

База v1 — STOMP 1.2. Расширения для типизированного конверта, многооперационных сессий, start/stop, ack, browse, durable и async completion документируются и версионируются. STOMP и Protobuf — выбираемые протоколы каждого из четырёх SDK; их критерии и межъязыковая матрица задаются отдельным изменением 73-sdk-profiles. Эта постановка не назначает нового формата или версии протокола. XA и recovery имеют отдельный контракт 75.

## Entity inventory

| Сущность | Kind | Роль |
|---|---|---|
| `BrokerServer` | type | SDD 73 |
| `WireCodec` | type | SDD 73 |
| `BrokerDispatcher` | type | SDD 73 |
| `RemoteSession` | type | SDD 73 |
| `CapabilitySet` | type | SDD 73 |
| `CppClient` | type | SDD 73 |
| `AuthorizationPolicy` | type | SDD 73 |
| `BrokerMetrics` | type | SDD 73 |
| `WireContractTest` | test-suite | SDD 73 |
| `DestinationDeliveryOverrides` | config | Четыре опциональные настройки |

## Rollback

До выпуска откатить код и зависимые изменения по цепочке INT-01 в порядке, обратном зависимостям.
Если использовался изменённый persistent формат или новая версия wire, перед откатом проверить
чтение старой версией на восстановленной копии и применить описанную для неё миграцию или restore.
Незавершённые принятые операции не выбрасываются ради запуска старой сборки.
