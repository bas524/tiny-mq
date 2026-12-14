#include "QueueBrowser.h"

namespace tiny_mq {
QueueBrowser::QueueBrowser(Destination::Ptr destination, std::shared_ptr<Selector> selector)
    : _destination(std::move(destination)), _selector(std::move(selector)) {}

std::vector<Message::Ptr> QueueBrowser::enumerate() const {
  return _destination->_queue->snapshot(_selector.get());
}

std::optional<std::vector<Message::Ptr>> QueueBrowser::enumerateBounded(
    std::size_t maxCount, std::size_t maxEncodedBytes,
    const std::function<std::optional<std::size_t>(const Message&)>& encodedSize) const {
  return _destination->_queue->snapshotBounded(_selector.get(), maxCount, maxEncodedBytes, encodedSize);
}
}
