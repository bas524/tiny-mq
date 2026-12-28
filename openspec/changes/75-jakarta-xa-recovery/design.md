# Проектирование: 75 XA и устойчивое восстановление транзакций

## Architecture

XAResource представляет один RM с документированной идентичностью. Брокер хранит ветвь Xid и состояние ассоциации, готовности и решения. Журнал prepared и outcome переживает перезапуск; recovery перечисляет незавершённые ветви в соответствии с флагами.

### Persistence / wire implications

Двоичный Xid сохраняет formatId, gtrid и bqual. Для stage и outcome фиксируются допустимые переходы, повтор, ошибки протокола XA и восстановление при потерянном ответе. Обратимая миграция не теряет prepared branches.

## Entity inventory

| Сущность | Kind | Роль |
|---|---|---|
| `XaBranch` | type | SDD 75 |
| `XaBranchJournal` | type | SDD 75 |
| `TinyXaConnectionFactory` | type | SDD 75 |
| `TinyXaSession` | type | SDD 75 |
| `TinyXaJmsContext` | type | SDD 75 |
| `TinyXaResource` | type | SDD 75 |
| `RmIdentity` | type | SDD 75 |
| `XaRecoveryTest` | test-suite | SDD 75 |

## Rollback

До выпуска откатить код и зависимые изменения по цепочке INT-01 в порядке, обратном зависимостям.
Если использовался изменённый persistent формат или новая версия wire, перед откатом проверить
чтение старой версией на восстановленной копии и применить описанную для неё миграцию или restore.
Незавершённые принятые операции не выбрасываются ради запуска старой сборки.
