# Проектирование: 76 Jakarta EE, JTA, MDB и адаптер Jakarta Connectors

## Architecture

Java-провайдер, серверный consumer, адаптер и контейнер имеют разные жизненные циклы. JTA владеет транзакцией, контейнер владеет потоками и scope injected JMSContext, broker хранит порядок и исход. Адаптер связывает managed connection, ActivationSpec и endpoint без ручного управления из приложения.

### Persistence / wire implications

XA и local outcomes переиспользуют 72/75. Конфигурация activation отображает стандартные имена; secrets передаются конфигурацией контейнера, не сохраняются в проверочные артефакты.

## Entity inventory

| Сущность | Kind | Роль |
|---|---|---|
| `ConnectionConsumer` | type | SDD 76 |
| `ServerSessionBridge` | type | SDD 76 |
| `TinyResourceAdapter` | type | SDD 76 |
| `TinyActivationSpec` | type | SDD 76 |
| `TinyManagedConnectionFactory` | type | SDD 76 |
| `ManagedContextBridge` | type | SDD 76 |
| `EndpointDelivery` | type | SDD 76 |
| `EeContractTest` | test-suite | SDD 76 |

## Rollback

До выпуска откатить код и зависимые изменения по цепочке INT-01 в порядке, обратном зависимостям.
Если использовался изменённый persistent формат или новая версия wire, перед откатом проверить
чтение старой версией на восстановленной копии и применить описанную для неё миграцию или restore.
Незавершённые принятые операции не выбрасываются ради запуска старой сборки.
