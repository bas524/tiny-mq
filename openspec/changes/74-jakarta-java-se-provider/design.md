# Проектирование: 74 Java SE провайдер Jakarta Messaging 3.1

## Architecture

Java клиент реализует API jakarta.jms 3.1 с классами провайдера за интерфейсами. Один transport connection обслуживает отдельные состояния сессий. Общая модель конверта, lifecycle и исключений переиспользуется во всех API. JNDI возвращает конфигурацию, соединение открывается при явной операции клиента.

### Persistence / wire implications

Клиент проверяет capabilities до первой операции, связанной с конкретным расширением wire. При смене версии проверяются serializable/referenceable конфигурации и отказ несовместимой версии.

## Entity inventory

| Сущность | Kind | Роль |
|---|---|---|
| `jakarta.jms` | API | SDD 74 |
| `TinyConnectionFactory` | type | SDD 74 |
| `TinyConnection` | type | SDD 74 |
| `TinySession` | type | SDD 74 |
| `TinyJmsContext` | type | SDD 74 |
| `TinyMessageProducer` | type | SDD 74 |
| `TinyMessageConsumer` | type | SDD 74 |
| `TinyNamingProvider` | type | SDD 74 |
| `JmsErrorMapper` | type | SDD 74 |
| `JavaProviderTest` | test-suite | SDD 74 |

## Rollback

До выпуска откатить код и зависимые изменения по цепочке INT-01 в порядке, обратном зависимостям.
Если использовался изменённый persistent формат или новая версия wire, перед откатом проверить
чтение старой версией на восстановленной копии и применить описанную для неё миграцию или restore.
Незавершённые принятые операции не выбрасываются ради запуска старой сборки.
