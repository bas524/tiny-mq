#include "StompConnection.h"
#include "StompCodec.h"
#include "Connection.h"
#include <charconv>
#include <bit>
#include <map>
#include <variant>
#include <Poco/Unicode.h>
#include <Poco/UTF8Encoding.h>

#include <algorithm>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>

namespace tiny_mq {
namespace {
using Millis = std::chrono::milliseconds;
bool durationFits(Millis value, unsigned factor = 1) {
  const auto maximum = std::chrono::duration_cast<Millis>(WireTime::duration::max()).count();
  return value.count() >= 0 && value.count() <= maximum / factor;
}
WireTime later(WireTime now, Millis delay, unsigned factor = 1) {
  if (!durationFits(delay, factor)) { throw std::runtime_error("syntax"); }
  const auto duration = std::chrono::duration_cast<WireTime::duration>(delay * factor);
  if (now > WireTime::max() - duration) { throw std::runtime_error("syntax"); }
  return now + duration;
}
Millis decimal(std::string_view value) {
  if (value.empty()) { throw std::runtime_error("syntax"); }
  Millis::rep number = 0;
  for (unsigned char c : value) {
    if (c < '0' || c > '9' || number > (Millis::max().count() - (c - '0')) / 10) {
      throw std::runtime_error("syntax");
    }
    number = number * 10 + (c - '0');
  }
  const Millis result(number);
  if (!durationFits(result)) { throw std::runtime_error("syntax"); }
  return result;
}
const std::string* header(const StompFrame& frame, std::string_view key) {
  for (const auto& [name, value] : frame.headers) {
    if (name == key) { return &value; }
  }
  return nullptr;
}
std::set<std::string> capabilities(const std::string* value) {
  std::set<std::string> result;
  if (!value) { return result; }
  std::size_t begin = 0;
  do {
    auto end = value->find(',', begin);
    if (end == std::string::npos) { end = value->size(); }
    auto token = value->substr(begin, end - begin);
    auto initial = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if (token.empty() || !initial(token.front()) ||
        !std::all_of(token.begin(), token.end(), [&](char c) { return initial(c) || c == '-'; }) ||
        !result.insert(token).second) { throw std::runtime_error("capability"); }
    begin = end + 1;
  } while (begin <= value->size());
  return result;
}
void version(const std::string* value) {
  if (!value) { throw std::runtime_error("version"); }
  bool selected = false;
  std::size_t begin = 0;
  do {
    auto end = value->find(',', begin);
    if (end == std::string::npos) { end = value->size(); }
    const std::string_view token(value->data() + begin, end - begin);
    const auto dot = token.find('.');
    auto digits = [](std::string_view text) {
      return !text.empty() && std::all_of(text.begin(), text.end(),
          [](char c) { return c >= '0' && c <= '9'; });
    };
    if (dot == std::string_view::npos || !digits(token.substr(0, dot)) ||
        !digits(token.substr(dot + 1))) { throw std::runtime_error("syntax"); }
    selected = selected || token == "1.2";
    begin = end + 1;
  } while (begin <= value->size());
  if (!selected) { throw std::runtime_error("version"); }
}
std::size_t receiptSize(const std::string& id, std::size_t budget) {
  std::size_t size = 22;
  if (size > budget) { throw std::length_error("budget"); }
  for (char c : id) {
    const std::size_t count = (c == '\\' || c == '\r' || c == '\n' || c == ':') ? 2 : 1;
    if (count > budget - size) { throw std::length_error("budget"); }
    size += count;
  }
  return size;
}
std::string receiptFrame(const std::string& id, std::size_t size) {
  std::string result;
  result.reserve(size);
  result = "RECEIPT\nreceipt-id:";
  for (char c : id) {
    switch (c) {
      case '\\': result += "\\\\"; break;
      case '\r': result += "\\r"; break;
      case '\n': result += "\\n"; break;
      case ':': result += "\\c"; break;
      default: result += c;
    }
  }
  result += "\n\n";
  result += '\0';
  return result;
}

constexpr std::string_view serviceDestination = "/_tinymq/operations-v1/results";
constexpr std::string_view commandDestination = "/_tinymq/operations-v1/commands";
constexpr std::string_view serviceId = "operations-v1-results";
constexpr std::string_view mediaType = "application/vnd.tinymq.operations-v1";
struct OperationError { std::string result; };
[[noreturn]] void invalid() { throw OperationError{"invalid-argument"}; }
void require(bool value) { if (!value) { invalid(); } }
std::optional<std::uint64_t> handleId(std::string_view text) {
  if (text.empty() || text.front() == '0' || text.size() > 20) { return {}; }
  std::uint64_t value;
  auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) { return {}; }
  return value;
}
bool commandId(std::string_view text) {
  return !text.empty() && text.size() <= 32 && std::all_of(text.begin(), text.end(), [](unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
  });
}
bool safeOctet(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '~' || c == '-';
}
std::string wireAddress(std::string_view core) {
  auto colon = core.find(':');
  if (colon == std::string_view::npos) { invalid(); }
  std::string prefix(core.substr(0, colon));
  if (prefix == "temp-queue") { prefix = "tmp-queue"; }
  if (prefix == "temp-topic") { prefix = "tmp-topic"; }
  std::string result = prefix + ':';
  constexpr char hex[] = "0123456789ABCDEF";
  auto name=core.substr(colon + 1);
  if(name.starts_with("//")) { name.remove_prefix(2); }
  for (unsigned char c : name) {
    if (safeOctet(c)) { result += static_cast<char>(c); }
    else { result += '%'; result += hex[c >> 4]; result += hex[c & 15]; }
  }
  return result;
}
void validUtf8(std::string_view text);
std::pair<destination::Type, std::string> parseAddress(std::string_view wire) {
  auto colon = wire.find(':');
  require(colon != std::string_view::npos && colon + 1 < wire.size());
  auto prefix = wire.substr(0, colon);
  destination::Type type;
  if (prefix == "queue") { type = destination::Queue; }
  else if (prefix == "topic") { type = destination::Topic; }
  else if (prefix == "tmp-queue") { type = destination::TemporaryQueue; }
  else if (prefix == "tmp-topic") { type = destination::TemporaryTopic; }
  else { invalid(); }
  std::string name;
  auto hex = [](char c) -> int { if (c >= '0' && c <= '9') { return c-'0'; } if (c >= 'A' && c <= 'F') { return c-'A'+10; } return -1; };
  for (std::size_t i = colon + 1; i < wire.size(); ++i) {
    unsigned char c = wire[i];
    if (c == '%') {
      require(i + 2 < wire.size());
      int a = hex(wire[i+1]), b = hex(wire[i+2]); require(a >= 0 && b >= 0);
      c = static_cast<unsigned char>(a*16+b); require(!safeOctet(c)); i += 2;
    } else { require(safeOctet(c)); }
    name += static_cast<char>(c);
  }
  require(name.size() <= 255);
  validUtf8(name);
  return {type, name};
}
std::string coreAddress(std::string_view wire) {
  const auto [type, name] = parseAddress(wire);
  return destination::TypeName(type) + "://" + name;
}
void validUtf8(std::string_view text) {
  unsigned remaining = 0; std::uint32_t value = 0, minimum = 0;
  for (unsigned char c : text) {
    if (remaining) {
      require((c & 0xc0) == 0x80); value = (value << 6) | (c & 63);
      if (--remaining == 0) { require(value >= minimum && value <= 0x10ffff && !(value >= 0xd800 && value <= 0xdfff)); }
    } else if (c < 128) { continue; }
    else if (c >= 0xc2 && c <= 0xdf) { remaining=1; value=c&31; minimum=128; }
    else if (c >= 0xe0 && c <= 0xef) { remaining=2; value=c&15; minimum=2048; }
    else if (c >= 0xf0 && c <= 0xf4) { remaining=3; value=c&7; minimum=65536; }
    else { invalid(); }
  }
  require(remaining == 0);
}
bool propertyName(const std::string& name) {
  if(name.empty()) { return false; }
  static const std::set<std::string> headers={"JMSMessageID","JMSTimestamp","JMSCorrelationID","JMSReplyTo","JMSDestination","JMSDeliveryMode","JMSRedelivered","JMSType","JMSExpiration","JMSDeliveryTime","JMSPriority","JMSXDeliveryCount"};
  if(headers.contains(name)) { return false; }
  auto upper=name; for(char& c:upper) { if(c>='a' && c<='z') { c=static_cast<char>(c-'a'+'A'); } }
  static const std::set<std::string> words={"TRUE","FALSE","NOT","AND","OR","BETWEEN","LIKE","IN","IS","ESCAPE"};
  if(words.contains(upper)) { return false; }
  Poco::UTF8Encoding encoding; std::size_t pos=0;
  while(pos<name.size()) {
    const bool first=pos==0; auto data=reinterpret_cast<const unsigned char*>(name.data()+pos);
    int length=encoding.sequenceLength(data,static_cast<int>(name.size()-pos));
    if(length<1 || static_cast<std::size_t>(length)>name.size()-pos) { return false; }
    int ch=encoding.convert(data); pos+=length;
    if(ch<0) { return false; }
    if(ch<128) {
      if(ch=='_'||ch=='$'||(ch>='A'&&ch<='Z')||(ch>='a'&&ch<='z')) { continue; }
      if(!first && ((ch>='0'&&ch<='9')||ch<9||(ch>=14&&ch<=27)||ch==127)) { continue; }
      return false;
    }
    Poco::Unicode::CharacterProperties props{}; Poco::Unicode::properties(ch,props); using U=Poco::Unicode;
    if(props.category==U::UCP_LETTER||props.type==U::UCP_LETTER_NUMBER||props.type==U::UCP_CURRENCY_SYMBOL||props.type==U::UCP_CONNECTOR_PUNCTUATION) { continue; }
    if(!first&&(props.type==U::UCP_DECIMAL_NUMBER||props.type==U::UCP_SPACING_MARK||props.type==U::UCP_NON_SPACING_MARK||props.type==U::UCP_FORMAT||ch<=159)) { continue; }
    return false;
  }
  return true;
}
struct Value {
  unsigned tag = 0;
  std::uint64_t bits = 0;
  std::string text;
  std::vector<Value> list;
  std::map<std::string, Value> map;
};
struct Reader {
  std::string_view data;
  std::size_t offset = 0;
  std::uint64_t number(unsigned count) {
    require(count <= data.size() - offset);
    std::uint64_t n = 0; while (count--) { n = (n << 8) | static_cast<unsigned char>(data[offset++]); } return n;
  }
  std::string take(std::size_t count) {
    require(count <= data.size() - offset); std::string result(data.substr(offset,count)); offset += count; return result;
  }
  std::string string() { auto result = take(number(4)); validUtf8(result); return result; }
  std::map<std::string,Value> map() {
    auto count = number(2); require(count <= 256 && count <= (data.size()-offset)/5);
    std::map<std::string,Value> result; std::string previous;
    while (count--) { auto key = string(); require(result.empty() || previous < key); previous=key; result.emplace(std::move(key), value(true)); }
    return result;
  }
  Value value(bool scalar = false) {
    Value v; v.tag = static_cast<unsigned>(number(1)); require(v.tag <= (scalar ? 10u : 13u));
    switch (v.tag) {
      case 0: break;
      case 1: v.bits=number(1); require(v.bits <= 1); break;
      case 2: v.bits=number(1); break;
      case 3: case 10: v.bits=number(2); break;
      case 4: case 6: v.bits=number(4); break;
      case 5: case 7: v.bits=number(8); break;
      case 8: v.text=string(); break;
      case 9: case 13: v.text=take(number(4)); break;
      case 11: { auto count=number(2); require(count <= 256 && count <= data.size()-offset); while(count--) { v.list.push_back(value(true)); } break; }
      case 12: v.map=map(); break;
    }
    return v;
  }
  std::map<unsigned,Value> record(unsigned maxFields = 16) {
    require(take(4) == "TMQ1"); auto count=number(2); require(count <= maxFields && count <= (data.size()-offset)/2);
    std::map<unsigned,Value> result; unsigned previous=0;
    while (count--) { auto key=static_cast<unsigned>(number(1)); require(key > previous); previous=key; result.emplace(key,value()); }
    return result;
  }
  void end() { require(offset == data.size()); }
};
void put(std::string& out, std::uint64_t n, unsigned count) {
  for (unsigned i=count; i>0; --i) { out += static_cast<char>((n >> ((i-1)*8)) & 255); }
}
std::string sized(unsigned tag, std::string_view text) {
  if(text.size()>65536) { throw OperationError{"limit"}; }
  std::string out(1,static_cast<char>(tag)); put(out,text.size(),4); out += text; return out;
}
std::string integer(unsigned tag, std::uint64_t n, unsigned count) {
  std::string out(1,static_cast<char>(tag)); put(out,n,count); return out;
}
std::string record(const std::map<unsigned,std::string>& fields = {}) {
  std::string out="TMQ1"; put(out,fields.size(),2);
  for (const auto& [key,v] : fields) { put(out,key,1); out+=v; } return out;
}
template<class F> void visitValue(const Value& v, F&& f) {
  switch(v.tag) {
    case 0: f(property::String{}); break;
    case 1: f(property::Bool(v.bits != 0)); break;
    case 2: f(property::Byte(static_cast<int8_t>(v.bits))); break;
    case 3: f(property::Short(static_cast<int16_t>(v.bits))); break;
    case 4: f(property::Int(static_cast<int32_t>(v.bits))); break;
    case 5: f(property::Long(static_cast<int64_t>(v.bits))); break;
    case 6: f(property::Float(std::bit_cast<float>(static_cast<std::uint32_t>(v.bits)))); break;
    case 7: f(property::Double(std::bit_cast<double>(v.bits))); break;
    case 8: f(property::String(v.text)); break;
    case 9: f(property::Bytes(BytesVector(v.text.begin(),v.text.end()))); break;
    case 10: f(property::JavaChar(static_cast<char16_t>(v.bits))); break;
    default: invalid();
  }
}
std::string encodeAny(const Poco::Any& a) {
  if (a.empty()) { return std::string(1,'\0'); }
#define TMQ_PROPERTY(T, TAG, COUNT) \
  if (a.type() == typeid(property::T)) { const auto& v=Poco::RefAnyCast<property::T>(a); \
    if (v.isNull()) { return std::string(1,'\0'); } return integer(TAG,static_cast<std::uint64_t>(v.value()),COUNT); }
  TMQ_PROPERTY(Bool,1,1) TMQ_PROPERTY(Byte,2,1) TMQ_PROPERTY(Short,3,2) TMQ_PROPERTY(Int,4,4) TMQ_PROPERTY(Long,5,8)
  TMQ_PROPERTY(Char,10,2) TMQ_PROPERTY(JavaChar,10,2)
#undef TMQ_PROPERTY
  if (a.type() == typeid(property::Float)) { const auto& v=Poco::RefAnyCast<property::Float>(a); return v.isNull()?std::string(1,'\0'):integer(6,std::bit_cast<std::uint32_t>(v.value()),4); }
  if (a.type() == typeid(property::Double)) { const auto& v=Poco::RefAnyCast<property::Double>(a); return v.isNull()?std::string(1,'\0'):integer(7,std::bit_cast<std::uint64_t>(v.value()),8); }
  if (a.type() == typeid(property::String)) { const auto& v=Poco::RefAnyCast<property::String>(a); return v.isNull()?std::string(1,'\0'):sized(8,v.value()); }
  if (a.type() == typeid(property::Bytes)) { const auto& v=Poco::RefAnyCast<property::Bytes>(a); return v.isNull()?std::string(1,'\0'):sized(9,std::string_view(reinterpret_cast<const char*>(v.value().data()),v.value().size())); }
  invalid();
}
Message::Ptr decodeEnvelope(std::string_view data) {
  Reader r{data}; auto fields=r.record(3);
  Message::Headers headers;
  for (const auto& [key,v] : fields) {
    require(key >= 1 && key <= 3);
    if (key == 1) {
      require(v.tag == 8 || v.tag == 9);
      if (v.tag == 8) { headers.setCorrelationId(v.text); }
      else { headers.setCorrelationId(BytesVector(v.text.begin(),v.text.end())); }
    } else { require(v.tag == 8); if (key == 2) { headers.replyTo=coreAddress(v.text); } else { headers.setType(v.text); } }
  }
  auto props=r.map(); auto kind=r.number(1); Message::Ptr message;
  switch(kind) {
    case 0: message=std::make_shared<Message>(); break;
    case 1: { auto v=r.value(); require(v.tag==0 || v.tag==8); auto m=std::make_shared<TextMessage>(); if(v.tag==8) { m->setText(v.text); } message=m; break; }
    case 2: { auto v=r.value(); require(v.tag==9); auto m=std::make_shared<BytesMessage>(); m->setBytes(BytesVector(v.text.begin(),v.text.end())); message=m; break; }
    case 3: { auto v=r.value(); require(v.tag==12); auto m=std::make_shared<MapMessage>(); for(const auto& [key,x]:v.map) { visitValue(x,[&](auto propertyValue){ m->set(key,propertyValue); }); } message=m; break; }
    case 4: { auto v=r.value(); require(v.tag==11); auto m=std::make_shared<StreamMessage>(); for(const auto& x:v.list) { if(x.tag==0) { m->writeNull(); } else { visitValue(x,[&](auto propertyValue){ m->write(propertyValue.value()); }); } } message=m; break; }
    case 5: { auto v=r.value(); auto m=std::make_shared<ObjectMessage>(); if(v.tag!=0) { std::string name; if(v.tag==8) { require(!v.text.empty()); name=v.text; v=r.value(); } require(v.tag==9); m->setBody(BytesVector(v.text.begin(),v.text.end()),name); } message=m; break; }
    default: invalid();
  }
  r.end(); message->jmsHeaders=headers;
  // Text nullness is body metadata, independent of the three client headers.
  if(kind==1) { Reader body{data}; body.record(3); body.map(); body.number(1); message->jmsHeaders.nullText=body.value().tag==0; }
  for(const auto& [key,v]:props) {
    require(v.tag<=8 && propertyName(key));
    if(key=="JMSXGroupID") { require(v.tag==8); }
    if(key=="JMSXGroupSeq") { require(v.tag==4); }
    visitValue(v,[&](auto propertyValue){ message->setProperty(key,propertyValue); });
  }
  return message;
}
std::string encodeEnvelope(const Message& message, std::string_view address) {
  const auto& h=message.jmsHeaders; const std::string null(1,'\0');
  std::string correlation=null;
  const auto c=h.getCorrelationId();
  if(const auto* text=std::get_if<std::string>(&c)) { correlation=sized(8,*text); }
  if(const auto* data=std::get_if<BytesVector>(&c)) { correlation=sized(9,std::string_view(reinterpret_cast<const char*>(data->data()),data->size())); }
  auto out=record({{1,correlation},{2,h.replyTo.empty()?null:sized(8,wireAddress(h.replyTo))},
      {3,h.type.empty()&&!h.explicitEmptyType?null:sized(8,h.type)}, {4,sized(8,address)},
      {5,integer(4,message.isPersistent()?2:1,4)}, {6,integer(5,h.expiration,8)}, {7,integer(5,h.deliveryTime,8)},
      {8,integer(4,h.priority,4)}, {9,h.messageId.empty()?null:sized(8,h.messageId)}, {10,integer(5,h.timestamp,8)},
      {11,integer(1,h.redelivered,1)}, {12,integer(4,h.jmsDeliveryCount(),4)}});
  const auto json=message.Message::toJSON();
  const auto properties=json.get("properties").extract<Poco::JSON::Object>();
  std::vector<std::string> names; properties.getNames(names); std::sort(names.begin(),names.end());
  if(names.size()>256) { throw OperationError{"limit"}; }
  put(out,names.size(),2);
  for(const auto& name:names) { put(out,name.size(),4); out+=name; out+=encodeAny(*message.findProperty(name)); }
  switch(message.type()) {
    case Message::UNDEFINED: put(out,0,1); break;
    case Message::TEXT_MESSAGE: { const auto& m=static_cast<const TextMessage&>(message); put(out,1,1); out+=m.isTextNull()?null:sized(8,m.text()); break; }
    case Message::BYTES_MESSAGE: { const auto& m=static_cast<const BytesMessage&>(message); put(out,2,1); out+=sized(9,std::string_view(reinterpret_cast<const char*>(m.bytes().data()),m.bytes().size())); break; }
    case Message::MAP_MESSAGE: { const auto& m=static_cast<const MapMessage&>(message); put(out,3,1); put(out,12,1); auto keys=m.names(); std::sort(keys.begin(),keys.end()); put(out,keys.size(),2); for(const auto& key:keys) { put(out,key.size(),4); out+=key;
#define TMQ_MAP(T, ENUM) case property::ENUM: out+=encodeAny(Poco::Any(m.get<property::T>(key))); break;
      switch(m.valueType(key)) { TMQ_MAP(Bool,BOOLEAN_TYPE) TMQ_MAP(Byte,BYTE_TYPE) TMQ_MAP(Short,SHORT_TYPE) TMQ_MAP(Int,INTEGER_TYPE) TMQ_MAP(Long,LONG_TYPE) TMQ_MAP(Float,FLOAT_TYPE) TMQ_MAP(Double,DOUBLE_TYPE) TMQ_MAP(String,STRING_TYPE) TMQ_MAP(Bytes,BYTE_ARRAY_TYPE) TMQ_MAP(Char,CHAR_TYPE) TMQ_MAP(JavaChar,JAVA_CHAR_TYPE) case property::NULL_TYPE: out+=null; break; default: invalid(); }
#undef TMQ_MAP
    } break; }
    case Message::STREAM_MESSAGE: { auto m=static_cast<const StreamMessage&>(message); m.reset(); std::vector<std::string> values; while(!m.eof()) {
#define TMQ_STREAM(T, RAW, ENUM) case property::ENUM: values.push_back(encodeAny(Poco::Any(property::T(m.read<property::raw_type::RAW>())))); break;
      switch(m.nextValueType()) { TMQ_STREAM(Bool,boolean,BOOLEAN_TYPE) TMQ_STREAM(Byte,byte,BYTE_TYPE) TMQ_STREAM(Short,short_integer,SHORT_TYPE) TMQ_STREAM(Int,integer,INTEGER_TYPE) TMQ_STREAM(Long,long_integer,LONG_TYPE) TMQ_STREAM(Float,floating_point,FLOAT_TYPE) TMQ_STREAM(Double,double_point,DOUBLE_TYPE) TMQ_STREAM(String,string,STRING_TYPE) case property::BYTE_ARRAY_TYPE: values.push_back(encodeAny(Poco::Any(property::Bytes(m.read<BytesVector>())))); break; TMQ_STREAM(Char,character,CHAR_TYPE) TMQ_STREAM(JavaChar,java_character,JAVA_CHAR_TYPE) case property::NULL_TYPE: m.readNull(); values.push_back(null); break; default: invalid(); }
#undef TMQ_STREAM
    } put(out,4,1); put(out,11,1); put(out,values.size(),2); for(const auto& v:values) { out+=v; } break; }
    case Message::OBJECT_MESSAGE: { const auto& m=static_cast<const ObjectMessage&>(message); put(out,5,1); if(!m.hasSerializedBody()) { out+=null; } else { if(!m.className().empty()) { out+=sized(8,m.className()); } out+=sized(9,std::string_view(reinterpret_cast<const char*>(m.body().data()),m.body().size())); } break; }
  }
  return out;
}
std::string escapeHeader(std::string_view text) {
  std::string out;
  for(char c:text) { switch(c) { case '\\': out+="\\\\"; break; case '\n': out+="\\n"; break; case '\r': out+="\\r"; break; case ':': out+="\\c"; break; default: out+=c; } } return out;
}
struct Finished {};
}

namespace internal {
std::optional<std::uint64_t> nextOperationsId(std::uint64_t& next) noexcept {
  if (next == 0) { return std::nullopt; }
  const auto result = next;
  next = next == std::numeric_limits<std::uint64_t>::max() ? 0 : next + 1;
  return result;
}
}  // namespace internal

struct StompConnection::Impl : std::enable_shared_from_this<StompConnection::Impl> {
  WireLimits limits;
  Exchange* exchange = nullptr;
  StompCodec codec;
  WireTime handshakeDeadline;
  bool connected = false;
  bool confirmed = false;
  bool closed = false;
  std::size_t connectedRemaining = 0;
  std::size_t pending = 0;
  Millis incoming{0};
  Millis outgoing{0};
  WireTime lastRx{};
  WireTime lastTx{};


  struct Resource {
    std::string session;
    Destination::Ptr destination;
    Consumer::Ptr consumer;
    std::vector<Message::Ptr> snapshot;
    std::size_t cursor = 0;
    enum Kind { destinationKind, consumerKind, browserKind } kind = destinationKind;
  };
  struct Delivery {
    std::string session, consumer;
    Message::Ptr message;
    Consumer::Ptr owner;
    std::size_t bytes;
  };
  struct LogicalSession { Session* core; std::string mode; };
  struct State {
    std::shared_ptr<Connection> connection;
    std::map<std::string,LogicalSession> sessions;
    std::map<std::string,Resource> resources;
    std::map<std::string,Delivery> deliveries;
    std::uint64_t nextHandle = 1, nextToken = 1;
    unsigned createdSessions = 0;
    bool clientWindow = true;
    std::string clientId;
    std::string allocate(bool token = false) {
      auto id=internal::nextOperationsId(token?nextToken:nextHandle);
      if(!id) { throw OperationError{"limit"}; } return std::to_string(*id);
    }
    void clearDeliveries(const std::string& sid) {
      std::erase_if(deliveries,[&](const auto& entry){ return entry.second.session==sid; });
    }
  } state;
  struct Command {
    std::string id, operation, session;
    std::map<unsigned,Value> args;
    Message::Ptr message;
    std::string text(unsigned key, std::string fallback = {}) const {
      const auto found=args.find(key); return found==args.end()?fallback:found->second.text;
    }
    std::int64_t number(unsigned key, std::int64_t fallback = 0) const {
      const auto found=args.find(key); return found==args.end()?fallback:static_cast<std::int64_t>(found->second.bits);
    }
  };
  struct Completion {
    State state;
    Command command;
    std::string result = "ok";
    std::string body = record();
    std::optional<Delivery> delivery;
    std::string token, address;
  };
  bool operations = false, subscribed = false, subscriptionReady = false;
  std::size_t subscriptionEnd = 0, enqueued = 0, writtenTotal = 0;
  std::size_t reserved = 0, terminalEnd = 0;
  std::string active;
  std::uint64_t generation = 0, nextMessage = 1;
  std::function<bool(std::function<void()>,std::function<void()>)> submit;
#ifdef ENABLE_TESTS
  internal::WireOperationObserver observe;
  internal::WireBusyBudgetClamp clamp;
#endif
  std::optional<Completion> ready;
  std::function<void(std::function<void()>)> cleanup;

  void observation(int point, const std::string& id, bool ok = false) {
#ifdef ENABLE_TESTS
    if(observe) { observe({static_cast<internal::WireOperationTestPoint>(point),generation,id,ok}); }
#else
    static_cast<void>(point); static_cast<void>(id); static_cast<void>(ok);
#endif
  }
  std::string messageFrame(const Command& command, std::string_view outcome, std::string_view body,
                           const Completion* delivery = nullptr) {
    const auto messageId=internal::nextOperationsId(nextMessage);
    if(!messageId) { throw std::length_error("message IDs exhausted"); }
    std::string out="MESSAGE\nsubscription:"+std::string(serviceId)+"\nmessage-id:"+std::to_string(*messageId)+
        "\ndestination:"+std::string(serviceDestination)+"\nx-tinymq-command-id:"+command.id+'\n';
    if(!command.session.empty()) { out+="x-tinymq-session:"+command.session+'\n'; }
    if(delivery) {
      out+="x-tinymq-consumer:"+delivery->delivery->consumer+"\nx-tinymq-ack:"+delivery->token+
          "\nx-tinymq-destination:"+escapeHeader(delivery->address)+'\n';
    } else { out+="x-tinymq-result:"+std::string(outcome)+'\n'; }
    out+="content-type:"+std::string(mediaType)+"\ncontent-length:"+std::to_string(body.size())+"\n\n";
    out+=body; out+='\0'; return out;
  }
  void refusal(const Command& command, const std::string& outcome, WireResult& result, std::size_t& budget) {
    auto receipt=receiptFrame(command.id,receiptSize(command.id,budget));
    auto message=messageFrame(command,outcome,record());
    const auto size=receipt.size()+message.size();
    auto available=budget>=reserved?budget-reserved:0;
#ifdef ENABLE_TESTS
    if(outcome=="busy" && clamp) { available=std::min(available,clamp(generation,command.id,available,size)); }
#endif
    if(size>available) { throw std::length_error("refusal budget"); }
    append(result,receipt,budget); append(result,message,budget);
  }
  void parseCommand(const StompFrame& frame, Command& c) {
    c.id=*header(frame,"receipt");
    auto op=header(frame,"x-tinymq-operation"); require(op); c.operation=*op;
    static const std::set<std::string> connectionOps={"CONNECTION_START","CONNECTION_STOP","CLIENT_ID_SET","SESSION_OPEN"};
    static const std::set<std::string> sessionOps={"SESSION_CLOSE","RECOVER","COMMIT","ROLLBACK","DESTINATION_OPEN","DESTINATION_RESOLVE","DESTINATION_CLOSE","DESTINATION_DELETE","SUBSCRIBE","SUBSCRIPTION_CLOSE","UNSUBSCRIBE","SEND","RECEIVE","ACK_SESSION","ACK_DELIVERY","BROWSE_OPEN","BROWSE_NEXT","BROWSE_CLOSE"};
    require(connectionOps.contains(c.operation)||sessionOps.contains(c.operation));
    const auto sid=header(frame,"x-tinymq-session");
    if(sessionOps.contains(c.operation)) { require(sid && handleId(*sid)); c.session=*sid; }
    else { require(!sid); }
    require(header(frame,"content-type") && *header(frame,"content-type")==mediaType && header(frame,"content-length"));
    static const std::set<std::string> allowed={"destination","receipt","x-tinymq-operation","x-tinymq-session","content-type","content-length"};
    for(const auto& [key,value]:frame.headers) { static_cast<void>(value); require(allowed.contains(key)); }
    Reader reader{std::string_view(reinterpret_cast<const char*>(frame.body.data()),frame.body.size())}; c.args=reader.record(); reader.end();
    auto schema=[&](std::initializer_list<std::pair<unsigned,unsigned>> requiredFields,
                    std::initializer_list<std::pair<unsigned,unsigned>> optionalFields = {}) {
      for(const auto& [key,tag]:requiredFields) { require(c.args.contains(key) && c.args.at(key).tag==tag); }
      for(const auto& [key,v]:c.args) {
        bool found=false;
        for(const auto& pair:requiredFields) { if(pair.first==key) { found=true; require(v.tag==pair.second); } }
        for(const auto& pair:optionalFields) { if(pair.first==key) { found=true; require(v.tag==pair.second); } }
        require(found);
      }
    };
    const auto& name=c.operation;
    if(name=="CLIENT_ID_SET" || name=="SESSION_OPEN" || name=="DESTINATION_RESOLVE" || name=="UNSUBSCRIBE") { schema({{1,8}}); }
    else if(name=="DESTINATION_OPEN") { schema({{1,8}},{{2,8}}); }
    else if(name=="SUBSCRIBE") { schema({{1,8},{2,8}},{{3,8},{4,8},{5,1}}); }
    else if(name=="SEND") { schema({{1,8},{2,13}},{{3,4},{4,4},{5,5},{6,5}}); c.message=decodeEnvelope(c.args.at(2).text);
      require(c.number(3,2)>=1 && c.number(3,2)<=2 && c.number(4,4)>=0 && c.number(4,4)<=9 && c.number(5)>=0 && c.number(6)>=0); }
    else if(name=="BROWSE_OPEN") { schema({{1,8}},{{2,8}}); }
    else if(name=="DESTINATION_CLOSE" || name=="DESTINATION_DELETE" || name=="SUBSCRIPTION_CLOSE" || name=="RECEIVE" || name=="BROWSE_NEXT" || name=="BROWSE_CLOSE") { schema({{1,8}}); }
    else if(name=="ACK_DELIVERY") { require(c.args.size()==1 && c.args.contains(1) && (c.args.at(1).tag==8 || c.args.at(1).tag==11)); }
    else { schema({}); }
    if(name=="CLIENT_ID_SET") { require(!c.text(1).empty() && c.text(1).size()<=1024); }
    if(name=="UNSUBSCRIBE") { require(!c.text(1).empty() && c.text(1).size()<=1024); }
    if(name=="SESSION_OPEN") { require(std::set<std::string>{"auto","client","individual","dups-ok","transacted"}.contains(c.text(1))); }
    if(name=="DESTINATION_OPEN") {
      auto type=c.text(1); require(type=="queue"||type=="topic"||type=="tmp-queue"||type=="tmp-topic");
      if(type=="queue"||type=="topic") { require(c.args.contains(2) && !c.text(2).empty() && c.text(2).size()<=255); }
      else { require(!c.args.contains(2)); }
    }
    if(name=="DESTINATION_RESOLVE") { auto address=parseAddress(c.text(1)); require(address.first==destination::TemporaryQueue || address.first==destination::TemporaryTopic); }
    if(!c.session.empty() && !state.sessions.contains(c.session)) { throw OperationError{"invalid-handle"}; }
    if(!c.session.empty()) {
      const auto& mode=state.sessions.at(c.session).mode;
      if(name=="COMMIT"||name=="ROLLBACK") { require(mode=="transacted"); }
      if(name=="RECOVER") { require(mode!="transacted"); }
      if(name=="ACK_SESSION") { require(mode=="client"); }
      if(name=="ACK_DELIVERY") {
        require(mode=="auto"||mode=="individual"||mode=="dups-ok"); const auto& v=c.args.at(1);
        std::vector<std::string> tokens;
        if(mode=="dups-ok") { require(v.tag==11 && !v.list.empty() && v.list.size()<=32); for(const auto& x:v.list) { require(x.tag==8); tokens.push_back(x.text); } }
        else { require(v.tag==8); tokens.push_back(v.text); }
        std::set<std::string> unique;
        for(const auto& token:tokens) { require(handleId(token).has_value() && unique.insert(token).second); }
        for(const auto& token:tokens) { auto it=state.deliveries.find(token); if(it==state.deliveries.end()||it->second.session!=c.session) { throw OperationError{"invalid-handle"}; } }
      }
    }
    const bool destinationHandle=name=="SEND"||name=="SUBSCRIBE"||name=="BROWSE_OPEN"||name=="DESTINATION_CLOSE"||name=="DESTINATION_DELETE";
    const bool consumerHandle=name=="RECEIVE"||name=="SUBSCRIPTION_CLOSE";
    const bool browserHandle=name=="BROWSE_NEXT"||name=="BROWSE_CLOSE";
    if(destinationHandle||consumerHandle||browserHandle) {
      require(handleId(c.text(1)).has_value()); auto it=state.resources.find(c.text(1));
      const auto kind=destinationHandle?Resource::destinationKind:consumerHandle?Resource::consumerKind:Resource::browserKind;
      if(it==state.resources.end()||it->second.session!=c.session||it->second.kind!=kind) { throw OperationError{"invalid-handle"}; }
    }
    if(name=="BROWSE_OPEN") { require(c.text(2).size()<=1024); }
    if(name=="SUBSCRIBE") {
      const auto& d=state.resources.at(c.text(1)).destination; auto type=c.text(2);
      require(type=="queue"||type=="topic"||type=="durable"||type=="shared"||type=="shared-durable");
      require((type=="queue")==d->isQueueFamily());
      if(type=="queue"||type=="topic") { require(!c.args.contains(4)); } else { require(c.args.contains(4)&&!c.text(4).empty()); }
      if(type=="queue"||type=="shared"||type=="shared-durable") { require(!c.args.contains(5)); }
      if(type=="durable"||type=="shared-durable") { require(d->type()==destination::Topic); }
      if(type=="durable") { require(!state.clientId.empty()); }
      require(c.text(3).size()<=1024 && c.text(4).size()<=1024);
    }
  }
  static void execute(Completion& done) {
    auto& st=done.state; const auto& c=done.command; const auto& op=c.operation;
    try {
      if(op=="CONNECTION_START" || op=="CONNECTION_STOP") { st.clientWindow=false; if(op=="CONNECTION_START") { st.connection->start(); } else { st.connection->stop(); } }
      else if(op=="CLIENT_ID_SET") { if(!st.clientWindow) { throw OperationError{"failed"}; } st.connection->setClientID(c.text(1)); st.clientId=c.text(1); st.clientWindow=false; }
      else if(op=="SESSION_OPEN") {
        if(st.createdSessions>=32) { throw OperationError{"limit"}; }
        auto id=st.allocate(); auto mode=c.text(1); auto ack=Session::INDIVIDUAL_ACKNOWLEDGE;
        if(mode=="client") { ack=Session::CLIENT_ACKNOWLEDGE; } else if(mode=="transacted") { ack=Session::SESSION_TRANSACTED; }
        auto& session=st.connection->createSession(ack); st.sessions.emplace(id,LogicalSession{&session,mode}); ++st.createdSessions; st.clientWindow=false; done.command.session=id;
      } else {
        auto& session=*st.sessions.at(c.session).core;
        auto clear=[&]{ st.clearDeliveries(c.session); };
        if(op=="SESSION_CLOSE") { session.close(); clear(); std::erase_if(st.resources,[&](const auto& entry){ return entry.second.session==c.session; }); st.sessions.erase(c.session); }
        else if(op=="COMMIT") { session.commit(); clear(); }
        else if(op=="ROLLBACK") { session.rollback(); clear(); }
        else if(op=="RECOVER") {
          std::vector<Message::Ptr> returned;
          struct RecoverScope {
            std::vector<Message::Ptr>* previous;
            ~RecoverScope() { Destination::_wireRecoverReturns = previous; }
          } scope{Destination::_wireRecoverReturns};
          Destination::_wireRecoverReturns = &returned;
          session.recover();
          clear();
        }
        else if(op=="ACK_SESSION") { session.acknowledge(); clear(); }
        else if(op=="ACK_DELIVERY") {
          std::vector<std::string> tokens; const auto& v=c.args.at(1);
          if(v.tag==8) { tokens.push_back(v.text); } else { for(const auto& x:v.list) { tokens.push_back(x.text); } }
          for(const auto& token:tokens) {
            auto& d=st.deliveries.at(token);
            try { d.owner->acknowledgeOn(*d.message); st.deliveries.erase(token); }
            catch(...) { throw OperationError{tokens.size()>1?"unknown":"failed"}; }
          }
        } else if(op=="UNSUBSCRIBE") {
          try { session.unsubscribe(c.text(1)); }
          catch (const std::invalid_argument& error) {
            if (std::string_view(error.what()) == "unknown durable subscription") { throw OperationError{"failed"}; }
            throw;
          }
        }
        else if(op=="DESTINATION_OPEN" || op=="DESTINATION_RESOLVE" || op=="SUBSCRIBE" || op=="BROWSE_OPEN") {
          if(st.resources.size()>=128) { throw OperationError{"limit"}; }
          const auto id=st.allocate(); Resource resource; resource.session=c.session;
          if(op=="DESTINATION_OPEN") {
            auto type=c.text(1);
            if(type=="tmp-queue") { resource.destination=session.createTemporaryQueue(); }
            else if(type=="tmp-topic") { resource.destination=session.createTemporaryTopic(); }
            else { resource.destination=session.createDestination(type=="queue"?destination::Queue:destination::Topic,c.text(2)); }
            done.body=record({{1,sized(8,id)},{2,sized(8,wireAddress(resource.destination->uri()))}});
          } else if(op=="DESTINATION_RESOLVE") {
            auto [type,name]=parseAddress(c.text(1));
            try { resource.destination=session.createDestination(type,name); } catch(...) { throw OperationError{"invalid-handle"}; }
            done.body=record({{1,sized(8,id)}});
          } else {
            resource.destination=st.resources.at(c.text(1)).destination;
            if(op=="SUBSCRIBE") {
              resource.kind=Resource::consumerKind; auto type=c.text(2);
              if(type=="durable") { resource.consumer=session.createDurableConsumer(resource.destination,c.text(4),c.text(3),c.number(5)!=0); }
              else if(type=="shared") { resource.consumer=session.createSharedConsumer(resource.destination,c.text(4),c.text(3)); }
              else if(type=="shared-durable") { resource.consumer=session.createSharedDurableConsumer(resource.destination,c.text(4),c.text(3)); }
              else {
                try { resource.consumer=session.createConsumer(resource.destination,c.text(3),c.number(5)!=0); }
                catch(const IllegalStateException&) { if(resource.destination->type()==destination::TemporaryQueue || resource.destination->type()==destination::TemporaryTopic) { throw OperationError{"invalid-handle"}; } throw; }
              }
            } else {
              require(resource.destination->isQueueFamily()); resource.kind=Resource::browserKind;
              const auto address=wireAddress(resource.destination->uri());
              auto snapshot=session.createQueueBrowser(resource.destination,c.text(2)).enumerateBounded(16,65536,[&](const Message& m)->std::optional<std::size_t>{ auto size=18+encodeEnvelope(m,address).size(); if(size>65536) { return {}; } return size; });
              if(!snapshot) { throw OperationError{"limit"}; } resource.snapshot=std::move(*snapshot);
            }
            done.body=record({{1,sized(8,id)}});
          }
          st.resources.emplace(id,std::move(resource));
        } else if(op=="DESTINATION_CLOSE"||op=="DESTINATION_DELETE"||op=="SUBSCRIPTION_CLOSE"||op=="BROWSE_CLOSE") {
          auto it=st.resources.find(c.text(1));
          if(op=="DESTINATION_DELETE") { auto temp=std::dynamic_pointer_cast<TemporaryDestination>(it->second.destination); require(bool(temp)); temp->remove(*st.connection); }
          if(op=="SUBSCRIPTION_CLOSE") { it->second.consumer->close(); }
          if(op=="DESTINATION_DELETE") {
            const auto destination=it->second.destination;
            std::erase_if(st.resources,[&](const auto& entry){ return entry.second.destination==destination; });
          } else { st.resources.erase(it); }
        } else if(op=="SEND") {
          auto producer=session.createProducer(st.resources.at(c.text(1)).destination);
          SendOptions options; options.deliveryMode=c.number(3,2)==2?Message::PERSISTENT:Message::NOT_PERSISTENT; options.priority=static_cast<int32_t>(c.number(4,4)); options.timeToLive=c.number(5); options.deliveryDelay=c.number(6);
          c.message->uuid=session.createRandomUUID();
          producer->send(*c.message,options); session.deleteProducer(producer->id());
        } else if(op=="RECEIVE") {
          if(st.deliveries.size()>=64 || st.nextToken==0) { throw OperationError{"limit"}; }
          std::size_t retained=0; for(const auto& [key,d]:st.deliveries) { static_cast<void>(key); retained+=d.bytes; }
          auto& resource=st.resources.at(c.text(1)); std::size_t encoded=0;
          const auto address=wireAddress(resource.destination->uri());
          auto receive=resource.consumer->receiveWireNoWait([&](const Message& m) { encoded=12+encodeEnvelope(m,address).size(); return encoded<=65536 && encoded<=4*1024*1024-retained; });
          if(receive.status==WireReceiveResult::Status::limit) { throw OperationError{"limit"}; }
          if(receive.status==WireReceiveResult::Status::delivered) {
            done.token=st.allocate(true); auto body=record({{2,sized(13,encodeEnvelope(*receive.message,address))}});
            Delivery delivery{c.session,c.text(1),receive.message,resource.consumer,body.size()}; st.deliveries.emplace(done.token,delivery); done.delivery=delivery; done.address=address;
            done.body=record({{1,integer(4,1,4)}});
          } else { done.body=record({{1,integer(4,0,4)}}); }
        } else if(op=="BROWSE_NEXT") {
          auto& resource=st.resources.at(c.text(1));
          if(resource.cursor==resource.snapshot.size()) { done.body=record({{1,integer(4,0,4)}}); }
          else { auto body=record({{1,integer(4,1,4)},{2,sized(13,encodeEnvelope(*resource.snapshot[resource.cursor],wireAddress(resource.destination->uri())))}}); if(body.size()>65536) { throw OperationError{"limit"}; } done.body=std::move(body); ++resource.cursor; }
        }
      }
    } catch(const OperationError& error) { done.result=error.result; done.body=record(); }
    catch(const IllegalStateException& error) {
      const std::string_view why(error.what());
      done.result=(why.find("destination is deleted")!=std::string_view::npos || why.find("temporary destination belongs")!=std::string_view::npos)?"invalid-handle":"failed";
      done.body=record();
    }
    catch(const InvalidSelectorException&) { done.result="invalid-argument"; done.body=record(); }
    catch(const std::invalid_argument&) { done.result="invalid-argument"; done.body=record(); }
    catch(const Poco::InvalidArgumentException&) { done.result="invalid-argument"; done.body=record(); }
    catch(...) { done.result="failed"; done.body=record(); }
  }
  void operationsCommand(const StompFrame& frame, WireResult& result, std::size_t& budget) {
    const auto* id=header(frame,"receipt");
    if(!id||!commandId(*id)||*id==active) { throw std::runtime_error("syntax"); }
    Command command; command.id=*id;
    // Parsing preserves correlation only for recognized session operations.
    try { parseCommand(frame,command); }
    catch(const OperationError& error) { refusal(command,error.result,result,budget); return; }
    if(!active.empty()) { refusal(command,"busy",result,budget); return; }
    const auto reservation=std::size_t{2048+2048+65536}+(command.operation=="RECEIVE"?2048+65536:0);
    if(budget<reservation) { refusal(command,"limit",result,budget); return; }
    auto completion=std::make_shared<Completion>(); completion->state=state; completion->command=command;
    auto self=shared_from_this();
    const auto receipt=receiptFrame(command.id,receiptSize(command.id,budget));
    append(result,receipt,budget); reserved=reservation-receipt.size(); active=command.id;
    const bool accepted=submit && submit([self,completion] {
      self->observation(0,completion->command.id); execute(*completion);
    },[self,completion] {
      const bool ok=completion->result=="ok";
      const auto completedId=completion->command.id;
      if(!self->closed) { self->ready=std::move(*completion); }
      else { self->reserved=0; self->observation(2,completedId,ok); }
    });
    if(!accepted) {
      result.output.pop_back(); pending-=receipt.size(); enqueued-=receipt.size(); budget+=receipt.size(); reserved=0; active.clear();
      refusal(command,"busy",result,budget);
    }
  }
  void retire(WireResult& result, std::size_t& budget) {
    if(!ready) { return; }
    auto done=std::move(*ready); ready.reset(); state=std::move(done.state); reserved=0;
    if(done.delivery) {
      const auto body=record({{2,sized(13,encodeEnvelope(*done.delivery->message,done.address))}});
      append(result,messageFrame(done.command,"",body,&done),budget);
    }
    append(result,messageFrame(done.command,done.result,done.body),budget); terminalEnd=enqueued;
    observation(2,done.command.id,done.result=="ok");
  }
  Impl(WireLimits settings, WireTime accepted)
      : limits(settings), codec(settings), handshakeDeadline(later(accepted, settings.handshake)) {}

  static WireResult immediate() { return {{}, std::nullopt, WireClose::immediate}; }
  void append(WireResult& result, const std::string& text, std::size_t& budget) {
    if (text.size() > budget || text.size() > std::numeric_limits<std::size_t>::max() - pending) {
      throw std::length_error("budget");
    }
    budget -= text.size();
    pending += text.size();
    enqueued += text.size();
    const auto data = std::as_bytes(std::span(text.data(), text.size()));
    result.output.emplace_back(data.begin(), data.end());
  }
  std::optional<WireTime> deadline() const {
    if (!confirmed) { return handshakeDeadline; }
    std::optional<WireTime> result;
    if (incoming.count() != 0) { result = later(lastRx, incoming, 2); }
    if (outgoing.count() != 0 && pending == 0) {
      const auto next = later(lastTx, outgoing);
      if (!result || next < *result) { result = next; }
    }
    return result;
  }
  void drain(WireResult& result) {
    result.close = WireClose::after_flush;
    result.deadline = connected && !confirmed ? std::optional{handshakeDeadline} : std::nullopt;
    closed = true;
    reserved = 0;
  }
  void dispatch(StompFrame&& frame, WireResult& result, std::size_t& budget, WireTime now) {
    if (!connected) {
      if (frame.command != "CONNECT" && frame.command != "STOMP") {
        throw std::runtime_error("unsupported-command");
      }
      version(header(frame, "accept-version"));
      const auto* host = header(frame, "host");
      if (!host || host->empty()) { throw std::runtime_error("syntax"); }
      Millis clientSend{0}, clientReceive{0};
      if (const auto* beat = header(frame, "heart-beat")) {
        const auto comma = beat->find(',');
        if (comma == std::string::npos) { throw std::runtime_error("syntax"); }
        clientSend = decimal(std::string_view(*beat).substr(0, comma));
        clientReceive = decimal(std::string_view(*beat).substr(comma + 1));
      }
      incoming = clientSend.count() && limits.heartbeat_receive.count()
          ? std::max(clientSend, limits.heartbeat_receive) : Millis{0};
      outgoing = clientReceive.count() && limits.heartbeat_send.count()
          ? std::max(clientReceive, limits.heartbeat_send) : Millis{0};
      // Validate even the latest possible timely confirmation before issuing CONNECTED.
      static_cast<void>(later(handshakeDeadline, incoming, 2));
      static_cast<void>(later(handshakeDeadline, outgoing));
      const auto offered = capabilities(header(frame, "x-tinymq-capabilities"));
      const auto required = capabilities(header(frame, "x-tinymq-required-capabilities"));
      operations = exchange && submit && offered.contains("framing-v1") && offered.contains("operations-v1") &&
          limits.frame_bytes >= 131072 && limits.header_bytes >= 1024 && limits.header_count >= 16 && limits.output_bytes >= 262144;
      for (const auto& token : required) {
        if (!offered.contains(token) || (token != "framing-v1" && !(token == "operations-v1" && operations))) { throw std::runtime_error("capability"); }
      }
      if(operations) { state.connection=std::shared_ptr<Connection>(new Connection(*exchange),[dispose=cleanup](Connection* connection) {
          dispose([connection] { delete connection; });
        }); codec.enableOperations(); }
      const auto send = std::to_string(limits.heartbeat_send.count());
      const auto receive = std::to_string(limits.heartbeat_receive.count());
      constexpr std::string_view prefix = "CONNECTED\nversion:1.2\nheart-beat:";
      const std::string capability = operations ? "x-tinymq-capabilities:framing-v1,operations-v1\n" : "x-tinymq-capabilities:framing-v1\n";
      const bool framing = offered.contains("framing-v1");
      const auto responseBytes = prefix.size() + send.size() + 1 + receive.size() + 3 +
          (framing ? capability.size() : 0);
      const auto* id = header(frame, "receipt");
      if (responseBytes > budget) { throw std::length_error("budget"); }
      const auto receiptBytes = id ? receiptSize(*id, budget - responseBytes) : 0;
      std::string response;
      response.reserve(responseBytes);
      response += prefix;
      response += send;
      response += ',';
      response += receive;
      response += '\n';
      if (framing) { response += capability; }
      response += '\n'; response += '\0';
      connectedRemaining = response.size();
      append(result, response, budget);
      if (id) { append(result, receiptFrame(*id, receiptBytes), budget); }
      connected = true;
      lastRx = lastTx = now;
    } else if (operations && (frame.command == "SEND" || frame.command == "SUBSCRIBE")) {
      const auto* destination=header(frame,"destination");
      const auto expected=frame.command=="SEND"?commandDestination:serviceDestination;
      if(!confirmed || !destination || *destination!=expected) { throw std::runtime_error("unsupported-command"); }
      if(frame.command=="SUBSCRIBE") {
        const auto* id=header(frame,"id"); const auto* ack=header(frame,"ack"); const auto* rid=header(frame,"receipt");
        if(subscribed || !id || *id!=serviceId || !ack || *ack!="auto" || !rid || !commandId(*rid) || !frame.body.empty()) { throw std::runtime_error("syntax"); }
        append(result,receiptFrame(*rid,receiptSize(*rid,budget)),budget); subscribed=true; subscriptionEnd=enqueued;
      } else {
        if(!subscriptionReady) { throw std::runtime_error("syntax"); }
        operationsCommand(frame,result,budget);
      }
    } else if (frame.command == "DISCONNECT") {
      if (const auto* id = header(frame, "receipt")) {
        const auto size = receiptSize(*id, budget);
        append(result, receiptFrame(*id, size), budget);
      }
      drain(result);
      if(operations) { observation(1,header(frame,"receipt")?*header(frame,"receipt"):std::string{}); }
      throw Finished{};
    } else { throw std::runtime_error("unsupported-command"); }
  }

  WireResult handle(const WireInput& input) {
    if (closed) { return immediate(); }
    if (std::holds_alternative<WireEof>(input.event) ||
        std::holds_alternative<WireFailure>(input.event) ||
        std::holds_alternative<WireStop>(input.event)) {
      closed = true; codec.eof(); return immediate();
    }
    WireResult result;
    auto budget = input.output_budget;
    try {
      retire(result,budget);
      if (!confirmed && input.now >= handshakeDeadline) {
        if (connected) { closed = true; return immediate(); }
        throw std::runtime_error("handshake-timeout");
      }
      if (const auto* bytes = std::get_if<WireBytes>(&input.event)) {
        if (confirmed && !bytes->bytes.empty()) { lastRx = input.now; }
        codec.feed(bytes->bytes, [&](StompFrame&& frame) {
          dispatch(std::move(frame), result, budget, input.now);
        });
      } else if (const auto* written = std::get_if<WireWritten>(&input.event)) {
        if (written->bytes == 0 || written->bytes > pending) { closed = true; return immediate(); }
        pending -= written->bytes;
        writtenTotal += written->bytes;
        if(subscribed && writtenTotal >= subscriptionEnd) { subscriptionReady=true; }
        if(terminalEnd && writtenTotal >= terminalEnd) { active.clear(); terminalEnd=0; }
        lastTx = input.now;
        if (connected && !confirmed) {
          connectedRemaining -= std::min(connectedRemaining, written->bytes);
          if (connectedRemaining == 0) { confirmed = true; lastRx = lastTx = input.now; }
        }
      }
      if (confirmed) {
        if (incoming.count() != 0 && input.now >= later(lastRx, incoming, 2)) {
          throw std::runtime_error("heartbeat-timeout");
        }
        if (outgoing.count() != 0 && pending == 0 && input.now >= later(lastTx, outgoing)) {
          append(result, "\n", budget);
        }
      }
      result.deadline = deadline();
    } catch (const Finished&) {
      return result;
    } catch (const std::length_error&) {
      closed = true; return immediate();
    } catch (const std::runtime_error& failure) {
      const std::string_view code(failure.what());
      constexpr std::string_view prefix = "ERROR\nmessage:";
      constexpr std::string_view versionHeader = "version:1.2\n";
      std::size_t responseBytes = prefix.size();
      for (const auto size : {code.size(), std::size_t{3},
                              code == "version" ? versionHeader.size() : std::size_t{0}}) {
        if (size > std::numeric_limits<std::size_t>::max() - responseBytes) {
          closed = true; return immediate();
        }
        responseBytes += size;
      }
      if (responseBytes > budget ||
          responseBytes > std::numeric_limits<std::size_t>::max() - pending) {
        closed = true; return immediate();
      }
      std::string response;
      response.reserve(responseBytes);
      response += prefix;
      response += code;
      response += '\n';
      if (code == "version") { response += versionHeader; }
      response += '\n'; response += '\0';
      try { append(result, response, budget); }
      catch (const std::length_error&) { closed = true; return immediate(); }
      drain(result);
    }
    return result;
  }
};

StompConnection::StompConnection(WireLimits limits, WireTime accepted)
    : impl_(std::make_shared<Impl>(limits, accepted)) {}
StompConnection::~StompConnection() noexcept = default;
void StompConnection::retireTransport() noexcept { impl_->closed = true; }
void StompConnection::bindExchange(Exchange& exchange) noexcept { impl_->exchange = &exchange; }
void StompConnection::bindRuntime(std::uint64_t generation,
    std::function<bool(std::function<void()>,std::function<void()>)> submit,
    const BrokerDependencies& dependencies,
    std::function<void(std::function<void()>)> cleanup) {
  impl_->generation=generation; impl_->submit=std::move(submit); impl_->cleanup=std::move(cleanup);
#ifdef ENABLE_TESTS
  impl_->observe=dependencies.observe_operations; impl_->clamp=dependencies.clamp_busy_budget;
#else
  static_cast<void>(dependencies);
#endif
}
WireResult StompConnection::handle(const WireInput& input) { return impl_->handle(input); }
}  // namespace tiny_mq
