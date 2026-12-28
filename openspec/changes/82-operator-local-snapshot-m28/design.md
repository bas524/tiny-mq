# Дизайн

## Architecture

ADR-0009, раздел «Решение» (arch/0009-destination-claim-and-ownership.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8) — У очереди и у каждой подписки собственное состояние доставки.

На 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8 BrokerServer::Impl содержит started/stopping, Exchange хранит реестр под _mutex, DeliveryState содержит десять priority bands под DestinationMutex. Публичной read-only статистики нет. Согласованный API:

```cpp
enum class BrokerHealth { not_started, running, stopping, stopped };
struct OperatorQueueSnapshot {
  BrokerHealth health;
  std::optional<std::uint64_t> readyBacklog;
};
OperatorQueueSnapshot BrokerServer::operatorSnapshot(const std::string& queueName) const;
```

queueName — непустое обычное имя постоянной queue в существующей форме ядра, без URI decoding. Невалидный аргумент — Poco::InvalidArgumentException. Отсутствующая очередь даёт nullopt и не создаётся; пустая существующая — 0. Пустой указатель exchange (exchange == nullptr) в injected BrokerDependencies — Poco::IllegalStateException. Жизнью BrokerServer/Exchange владеет caller; уничтожение объекта одновременно с вызовом запрещено как для остального API. Concurrent send/receive/commit/recover и чтение snapshot разрешены. По согласованному Owner варианту A чтение snapshot также разрешено параллельно stop() и завершению worker, включая аварийный выход. Одновременное чтение snapshot и вызов startLoopback() запрещены; caller сериализует их. Новая гарантия повторного start не вводится.

Health — только lifecycle этого экземпляра listener: not_started до успешного startLoopback; running после опубликованного успешного старта; stopping после начала stop до завершения worker; stopped после завершения stop. stop до start даёт stopped. Worker exit по внутренней ошибке также переводит health в stopped. Метрика не доказывает здоровье всех core/storage workers. Health и readyBacklog читаются отдельно: общий atomic snapshot между ними не обещается.

readyBacklog — точное количество записей, находящихся в ready priority bands данной обычной permanent queue в момент захвата её DeliveryState mutex. При покое точное; при конкуренции безопасное точечное значение того же ready-set, может устареть сразу после возврата. Исключаются изъятые claimed/inflight и записи вне bands: staged sends, ещё не вставленные prepared sends, scheduled delay/retry. Подготовленная запись, уже вставленная в band с неопубликованным _publication, учитывается: физический размер не фильтрует isPublished. Запись после recover включается, когда возвращена в ready-set; Commit может вставить записи до общей публикации; снимок учитывает их с момента физической вставки (Session.cpp:399–424). Несколько queue в одном commit могут наблюдаться раздельно по принятой ADR-0010 границе, snapshot не вводит cross-queue consistency. Уже истёкшие, но ещё физически находящиеся в bands записи учитываются до штатного удаления: это occupancy ready-set, не число немедленно подходящих конкретному consumer сообщений. Selectors, stopped connections, body checks и TTL не становятся новым eligibility oracle. Не сканировать/удалять истёкшие записи ради метрики. Активные body-check reservations, остающиеся физически в bands, учитываются до атомарного claim; уже изъятые claim не учитываются. ReadyBacklog использует AUTO_ACKNOWLEDGE либо wire seam; INDIVIDUAL_ACKNOWLEDGE изымает запись до predicate и не доказывает reservation (Consumer.cpp:175–222).

Предлагаются узкие внутренние методы Exchange::operatorReadyBacklog(name) и Destination::operatorReadyBacklog(), DeliveryState::operatorReadyBacklog(); точные signatures и доступ фиксирует защищённая подготовка. Exchange под registry lock берёт shared_ptr и отпускает lock перед queue lock. Сумма десяти deque::size под существующим DestinationMutex: O(число priority bands), без перебора сообщений, allocation, сериализации или I/O в queue critical section. Не добавлять счётчик на горячие send/receive: чтение агрегирует существующие размеры. Не удерживать registry и delivery locks одновременно. Передача обычного имени не создаёт очередь/consumer/claim. Для обычной permanent queue отдельный deleted-сценарий не вводится: удаление назначения доступно temporary; topic/temporary не принимаются через этот API.

ADR sources: arch/0004-build-targets-layout.md, arch/0009-destination-claim-and-ownership.md, arch/0010-atomic-local-delivery.md редакции 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8. Только broker transport обращается к core, обратных include/link зависимостей нет. Wire и persistence без изменений.

## Rollback

Удалить новые read-only методы и их вызовы одним срезом; сохранённые сообщения и форматы не затрагиваются.

## Уточнения v0.2 по базе

Destination.cpp:55–77,99–129,607–619,729–746,862–870: delay/retry до срока находятся вне bands; body-check закрепляет запись в исходном слоте до claim, поэтому учитывается. Claim изымает expired кандидата; обычный receive пропускает его и продолжает поиск. Snapshot сам TTL cleanup не выполняет. Message.h:246–249 задаёт expiration != 0 && nowMs >= expiration: TTL 10 истекает ровно в epoch+10; expiration=0 не истекает.

LocalTransactionJournal.cpp:267–276 уже предоставляет ENABLE_TESTS hook tiny_mq::internal::observeCommitPreparation(const std::function<void()>*); это существующая тестовая сущность, не новый API. Observer освобождается до snapshot и ожидания commit; очистка выполняется RAII после join. Ожидания ограничены сроком, subprocess страхует suite от зависания. BrokerDependencies::{exchange,factory,clock}, WireConnection и receiveChecked — существующие seams; использовать точные объявления базы. Исключение clock в run попадает в catch и завершение worker (BrokerServer.cpp:347–407); тест ждёт наблюдаемого завершения с ограниченным deadline, без sleep как доказательства.

Неуспешный bind до публикации старта оставляет not_started; повторный start после stop запрещён Poco::IllegalStateException и health остаётся stopped (BrokerServer.cpp:433–451). Штатный startLoopback использует порт 0: занятый порт не даёт надёжного bind-failure теста. Этот край проверяется независимым анализом BrokerServer.cpp:433–451, не выдаётся за исполненный тест. Ошибку создания worker после started отдельно не выдавать за проверенный bind-сценарий.

Имена topic и temporary не относятся к области обычных permanent queue. Условия точной исходной карточки v0.2: lookup только permanent queue по типу и точному имени; topic-only и temporary-only с таким именем дают nullopt, поскольку обычной queue нет. При наличии одноимённой permanent queue возвращается её occupancy независимо от других типов. queueName — любая непустая std::string как в createPermanent, без URI decoding, trim, проверки UTF-8 либо subscription identifier grammar; пустая строка даёт Poco::InvalidArgumentException. Непустое имя с пробелом или дефисом не является ошибкой формы. Exchange.cpp:272–285 не вызывает validateName; validateName:195–208 относится к subscription и не переносится на queue. Это сохранённая согласованная политика исходного пакета v0.2; новой нормы или решения Owner редакция v0.7 не вводит.

ADR binding REQ-82-1: ADR-0004 «Решение», зависимости core без сети и server → core/protocol; ADR-0009 «Решение», отдельное delivery state назначения; ADR-0010 «Решение», подготовка выходов и публикация после устойчивого решения. Редакция всех источников 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8. Наблюдение физической occupancy не заменяет границу видимости доставки.

Расширенные защищённые тесты уже подготовлены. Hook observeCommitPreparation предшествует вставке и удерживает registry lock: snapshot вызывается только после release observer и завершения commit, не проверяет раннюю границу под hook. Учёт вставленных неопубликованных записей дополнительно проверяется независимым анализом Session.cpp:399–424 и Destination.cpp:55–77, а не объявляется доказанным hook-тестом.

## Проверяемость v0.7
Успешный start означает созданный worker: ошибка до его создания не является успешным start и оставляет health not_started; это следует из определения running после успешного старта. При внутренней ошибке running сохраняется до фактического завершения run(), затем stopped; промежуточный catch не является внешним stop(). Закреплённое условие полученного пакета policy.scope_decision: пустое имя проверяется прежде наличия Exchange и всегда даёт Poco::InvalidArgumentException, включая отсутствие Exchange. Это не приписывается согласованному пакету v0.2. Коллизия storage identity сохраняет существующий отказ std::invalid_argument (Exchange.cpp:272–285), а не превращается в отсутствие очереди.
DeliveryScheduler.cpp:85–105 при ENABLE_TESTS и manual clock ограничивает ожидание двумя миллисекундами; setTestTime сам не является барьером публикации. Тест ждёт физическое появление записи с ограниченным steady-clock deadline, не использует sleep как oracle.
Подготовленная вставленная запись и сложность snapshot проверяются отдельными критериями независимого code review REQ-82-1 ниже. Это не результаты GTest. Нового seam и счётчиков на горячем пути не требуется.

Устойчивые ID указаны в колонке «Роль»: местный load_contract требует строго три колонки «Сущность | Kind | Роль»; имена сущностей сохранены.

## Entity inventory


| Сущность | Kind | Роль |
| --- | --- | --- |
| tiny_mq::BrokerHealth | type | ID: E82-1. Локальный lifecycle listener. |
| tiny_mq::OperatorQueueSnapshot | type | ID: E82-2. Health и optional ready-set occupancy. |
| tiny_mq::BrokerServer::operatorSnapshot | method | ID: E82-3. Локальная точка чтения. |
| tiny_mq::Exchange::operatorReadyBacklog | method | ID: E82-4. Невносящий изменений lookup обычной queue. |
| tiny_mq::Destination::operatorReadyBacklog | method | ID: E82-5. Доступ к queue delivery state. |
| tiny_mq::DeliveryState::operatorReadyBacklog | method | ID: E82-6. Сумма размеров priority bands под mutex. |
| OperatorSnapshotTest | test-suite | ID: E82-7. Защищённый контракт REQ-82-1. |
| tiny_mq::BrokerServer::Impl lifecycle state | storage-field | ID: E82-8. Приватное синхронизированное состояние опубликованного успешного старта и фактического завершения worker; точное имя/layout выбирает Producer в заданной области. Публичный API не расширяется. |

## Источник legacy send v0.7
Producer.cpp:57–61 выбирает _default лишь при его наличии; без defaults dispatch получает nullptr. Producer.cpp:99–109 заменяет reliability и priority только при options, а expiration/deliveryTime без options становятся 0/now. Поэтому установленный в Message persistent режим сохраняется в ReadyBacklog, ConcurrentSnapshot и retry TransactionAndDelay; defaults Producer.h сами по себе его не перекрывают.

ConcurrentSnapshot сохраняет FIFO local recover: возвращённая запись становится за уже готовыми записями той же priority band; сначала принимается оставшаяся исходная запись с deliveryCount=1, затем recovered с deliveryCount=2. Специальный wire immediate-return prefix не переносится на core recover (Consumer.cpp:323; Destination.cpp:76,779 базы). Изменения реализации доставки ради прежних ожиданий запрещены.

## Закрытие замечаний v0.7
Q1: E82-8 покрывает приватное состояние lifecycle, необходимое уже заданным running/not_started/stopped; это не новый публичный контракт. Оно синхронизировано с concurrent snapshot/stop/worker exit по существующим критериям.
Q2: BrokerServer.h:44–48 объявляет exchange = {}; productionDependencies() (BrokerServer.cpp:415–431) возвращает агрегат с factory, clock, writer, без четвёртого поля. Поэтому injected broker из MissingAndArguments действительно имеет exchange == nullptr. Фабрика зависимостей не подставляет Exchange; пустое имя всё равно проверяется первым.
Q3: Producer.h:23–28 задаёт порядок SendOptions: deliveryMode, priority, timeToLive, deliveryDelay. Поэтому {mode,4,10,0} означает TTL=10 и delay=0, а {mode,4,0,50} — TTL=0 и delay=50. RedeliveryPolicy.h:17–22 задаёт maxRedeliveries, backoffMs, maxBackoffMs, deadLetterQueue: {-1,50,50,{}} означает неограниченные retry и задержку 50 ms с потолком 50 ms.
Consumer.cpp:69–79,100–106,181 передаёт timeout receiveChecked напрямую; 0 не ждёт новой записи (при занятом mutex также возвращает сразу). В ReadyBacklog три записи посланы до вызова, connection запущено, AUTO_ACKNOWLEDGE consumer вызывает predicate на существующей записи. Ожидание release находится в самом тестовом predicate. Пока predicate удерживает reservation, физическая occupancy равна 3; после false результат incompatible и occupancy остаётся 3. Это не обещание блокирующего receiveChecked(...,0).

### Компактные цитаты базы вне reference_context
Следующие дословные выдержки из 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8 сохраняют прежний проверяемый контекст при лимите восьми reference_context файлов; они не являются новым поведением.

server/src/delivery/DeliveryScheduler.cpp, SHA256 42374341f3630c46b00d4a339912c0f5ac03ad827d43305c6f9736a318f2836b:
Строки 77–107:
```cpp
void DeliveryScheduler::run() {
  std::unique_lock<std::mutex> lock(_mutex);
  while (!_stop) {
    if (_pending.empty()) {
      _cv.wait(lock, [this] { return _stop || !_pending.empty(); });
      continue;
    }

    const int64_t deadlineMs = _pending.begin()->first;
    const uint64_t startVersion = _version;
    auto deltaMs = cappedWaitDeltaMs(deadlineMs, DeliveryClock::now());
#ifdef ENABLE_TESTS
    if (DeliveryClock::isManual()) deltaMs = std::min<int64_t>(deltaMs, 2);
#endif
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(deltaMs);
    const bool woken = _cv.wait_until(lock, deadline, [this, startVersion] { return _stop || _version != startVersion; });
    if (woken) {
      // Stopped, or a nearer deadline was inserted — re-evaluate the heap top.
      continue;
    }

    // Timed out: deliver every entry that is now due.
    const int64_t deliverUpToMs = DeliveryClock::now();
    while (!_pending.empty() && _pending.begin()->first <= deliverUpToMs) {
      auto it = _pending.begin();
      Entry entry = std::move(it->second);
      _pending.erase(it);
      lock.unlock();
      entry.deliver();
      lock.lock();
    }
```

server/src/routing/Exchange.cpp, SHA256 7385b0b8aae2686ee04fc4190e1b1ed05dea965d0e9d2c2a135fa5789257387e:
Строки 195–208:
```cpp
void validateName(const std::string& name) {
  if (name.empty() || name.size() > 128 * 4) throw std::invalid_argument("invalid subscription name length");
  Poco::UTF8Encoding encoding;
  const auto* next = reinterpret_cast<const unsigned char*>(name.data());
  const auto* end = next + name.size();
  size_t count = 0;
  while (next != end) {
    const auto length = encoding.sequenceLength(next, static_cast<int>(end - next));
    if (length <= 0 || length > end - next) throw std::invalid_argument("invalid UTF-8 subscription name");
    const auto character = encoding.convert(next);
    if (character < 0 || !javaIdentifierPart(character)) throw std::invalid_argument("invalid subscription name character");
    if (++count > 128) throw std::invalid_argument("invalid subscription name length");
    next += length;
  }
```
Строки 272–285:
```cpp
  const auto hash = destination::hash(type, name);
  const auto it = _destinations.find(hash);
  if (it != _destinations.end()) {
    if (it->second->type() != type || it->second->name() != name) {
      throw std::invalid_argument("destination storage identity conflict");
    }
    return it->second;
  }
  auto path = Poco::Path(_path).append(std::to_string(hash)).makeDirectory();
  auto data = Destination::Ptr(new Destination(*this, type, name, std::move(path)));
  _destinations.emplace(hash, data);
  return data;
}

```

server/src/session/Producer.cpp, SHA256 e670133e78149c0e86f4269319ac1305c74d1a974dac7d56f893c05396f1dd36:
Строки 56–61:
```cpp
void Producer::send(const Message& message) {
  auto& session = ensureOpen();
  const auto* options = _default ? &*_default : nullptr;
  if (!options) validateDelivery(message.reliability, message.jmsHeaders.priority);
  dispatch(session, message, options);
}
```
Строки 99–109:
```cpp
void Producer::dispatch(Session& session, const Message& message, const SendOptions* options, SendCompletion* completion) {
  // Provider headers are assigned on the accepted send, using one clock sample.
  const auto now = DeliveryClock::now();
  const auto& outgoing = message;
  auto& headers = outgoing.jmsHeaders;
  if (options) {
    outgoing.reliability = options->deliveryMode;
    headers.priority = options->priority;
  }
  headers.expiration = options && options->timeToLive != 0 ? DeliveryClock::add(now, options->timeToLive) : 0;
  headers.deliveryTime = options ? DeliveryClock::add(now, options->deliveryDelay) : now;
```
