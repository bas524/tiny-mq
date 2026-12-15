# Дизайн M-18

## Architecture

Точки изменения ограничены `Session::close()`. Сохраняется порядок
остановки dispatch с join, закрытия consumer, очистки staged sends и
возврата claims, отвязки producer/consumer и маркировки закрытия.
Применимость освобождения проверяется после действующих барьеров:
join listener/completion и ожидания выхода принятого блокирующего
receive при закрытии consumer. На эти барьеры ссылаются
`DeliveryContractTest.ListenerModeMatrix`, `AsyncSendBarriers` и
`ReceiveLifecycle`. Внешние одновременные вызовы операций одной
Session и её объектов за пределами действующей [ADR-0005](../../../../arch/0005-session-threading-model.md)
остаются вне поддерживаемой модели. Внешние
`shared_ptr` сохраняют закрытые объекты с прежним поведением.
На ветви освобождения после очистки подготовленных отправок
отдаётся прежняя ёмкость. Штатные commit/rollback продолжают переиспользовать
буфер живой сессии.

Сохраняется фактический порядок `Session.cpp:39–65` на `f0509cd`.
Вход из своего listener или completion callback бросает
`IllegalStateException` до изменения состояния. Исключение из
`_dispatch.shutdown()` распространяется до финализации. В этом
случае закрытие не освобождает принадлежащие сессии ресурсы и не
ставит отметку closed. После shutdown ошибка отдельного
`Consumer::close()` сохраняется, а закрытие остальных consumer,
очистка staged sends, возврат claims, отвязка producer и финализация
всех consumer продолжаются. `Consumer.cpp:331–388` сохраняет ожидание принятого receive в close
и закрытие допуска с ожиданием receive admission pins в
`finishSession()`, в том числе если первый `Consumer::close()`
вернул ошибку.

Явный close — любой вызов `Session::close()` вне деструктора
Session, включая вызов из `Connection::close()`. На `f0509cd`
`Connection.cpp:138–170` ставит `_closing = true` под мьютексом
Connection и снимает его перед обходом сессий. `_closed = true`
публикуется после обхода. Вызванная таким образом сессия проходит
ту же проверку флагов под мьютексом и сохраняет прежних владельцев.

После барьеров явный close под `Connection::_mutex` проверяет
`!Connection::_closing && !Connection::_closed`. Если условие
истинно, отделить владельцев producer/consumer и память staged sends,
оставляя их в локальных владельцах закрывающего потока. Если
Connection уже закрывается либо закрыта, объекты остаются во
владении Session, ёмкость и порядок уничтожения остаются прежними.
`Session::_closed` выставляется в обоих случаях до снятия
`Session::_closeMutex`. Отделённые объекты и прежняя allocation
освобождаются только после снятия `Connection::_mutex` и
`Session::_closeMutex`, до возврата инициирующего close или проброса
его первой сохранённой ошибки. Мьютекс Connection не удерживается
при join или других старых барьерах. Чтение флагов под мьютексом
Connection определяет ветвь при гонке двух видов close. Повторный
или параллельный close, увидевший `Session::_closed`, идемпотентен
и может вернуться, пока инициатор уничтожает отделённые ссылки.
Деструктор захвата listener в отделённом состоянии может вызвать
`Session::close()` или `Connection::close()` при живом внешнем
владельце Connection на всё время вызовов. Сессия уже отмечена
закрытой, а оба мьютекса сняты. После начала уничтожения
отделённых объектов инициатор close больше не обращается к
`this` или Connection. Он использует только локальные владельцы
и сохранённую ошибку. Освобождение последнего владельца Connection
во время активного метода остаётся вне модели. Ограничения
ADR-0005 и запрет close из собственного выполняемого callback
сохраняются.

`Session::~Session()` сохраняет старый путь закрытия без обращения
к мьютексу Connection. При сбое вставки в вектор неопубликованная
сессия может разрушаться под уже удерживаемым `Connection::_mutex`
(`Connection.cpp:30–36`, `f0509cd`). При разрушении Connection
его мьютекс уничтожается раньше `_sessions` по порядку членов
(`Connection.h:82–84`). Это важно и после прежней ошибки shutdown,
если первая попытка close не завершила сессию. В `Session.cpp`
допустим локальный признак деструкторного пути, например RAII с
сохранением и восстановлением `thread_local Session*`. Сигнатуры
и поля Session не меняются. [Reviewer](specs/connection/spec.md#scenario-sessionclose-releases-staged-send-capacity)
сверяет обе ветви явного закрытия и отсутствие нового доступа к
мьютексу Connection из деструктора.

`Session` уже имеет доступ к TransactionBuffer через friend, отдельная
правка хранилища транзакции не нужна. Порядок разрешения ошибок,
lifetime `Session&`, числовой wire handle
и его квота сохраняются. Перестройка владения и новый активный реестр
выходят за рамки этой задачи.

## Rollback

Откат изменения возвращает прежнее удержание ресурсов закрытой сессии.
Данные, wire и пользовательские сигнатуры при откате совместимы.

## Entity inventory

| Сущность | Kind | Роль |
| --- | --- | --- |
| `Session::close()` | method | Действующие барьеры, прекращение владения и закрытое состояние. |
| `Connection::_sessions` | storage-field | Стабильные объекты в порядке создания до разрушения Connection. Поле сохраняется. |
| `Session::_producers` | storage-field | Владение producer, прекращаемое на ветви открытого Connection. |
| `Session::_consumers` | storage-field | Владение consumer, прекращаемое после их финализации на ветви открытого Connection. |
| `TransactionBuffer::_sends` | storage-field | Массив staged sends, его ёмкость освобождается на ветви открытого Connection. |
| `DeliveryContractTest.SessionCloseReleasesOwnedResources` | test-suite | Проверяет освобождение принадлежащих Session объектов и прежний lifecycle. |
| `DeliveryContractTest.ConnectionCloseRetainsListenerOwnedResources` | test-suite | Проверяет время жизни consumer и захвата listener при закрытии соединения. |
