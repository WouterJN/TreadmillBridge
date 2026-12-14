#include "dircon_proto.h"

namespace dircon {

namespace {
const uint8_t kBase[16] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                           0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB};

const Characteristic* find(const std::vector<Service>& services, uint16_t uuid) {
  for (auto& s : services)
    for (auto& c : s.chars)
      if (c.uuid == uuid) return &c;
  return nullptr;
}
}  // namespace

size_t take(const uint8_t* buf, size_t len, Packet& out) {
  if (len < 6) return 0;
  size_t n = ((size_t)buf[4] << 8) | buf[5];
  if (len < 6 + n) return 0;
  out.msg = buf[1];
  out.seq = buf[2];
  out.resp = buf[3];
  out.body.assign(buf + 6, buf + 6 + n);
  return 6 + n;
}

std::vector<uint8_t> encode(const Packet& p) {
  std::vector<uint8_t> o;
  o.reserve(6 + p.body.size());
  o.push_back(0x01);
  o.push_back(p.msg);
  o.push_back(p.seq);
  o.push_back(p.resp);
  o.push_back((uint8_t)(p.body.size() >> 8));
  o.push_back((uint8_t)p.body.size());
  o.insert(o.end(), p.body.begin(), p.body.end());
  return o;
}

void putUuid(std::vector<uint8_t>& out, uint16_t uuid16) {
  size_t at = out.size();
  out.insert(out.end(), kBase, kBase + 16);
  out[at + 2] = (uint8_t)(uuid16 >> 8);
  out[at + 3] = (uint8_t)uuid16;
}

bool uuidAt(const std::vector<uint8_t>& body, size_t off, uint16_t& uuid16) {
  if (body.size() < off + 16) return false;
  uuid16 = (uint16_t)((body[off + 2] << 8) | body[off + 3]);
  return true;
}

Packet respond(const Packet& req, const std::vector<Service>& services, const Handlers& h) {
  Packet r;
  r.msg = req.msg;
  r.seq = req.seq;
  r.resp = RESP_OK;
  uint16_t u = 0;
  switch (req.msg) {
    case MSG_DISCOVER_SERVICES:
      for (auto& s : services) putUuid(r.body, s.uuid);
      break;
    case MSG_DISCOVER_CHARACTERISTICS: {
      if (!uuidAt(req.body, 0, u)) { r.resp = RESP_UNEXPECTED; break; }
      const Service* svc = nullptr;
      for (auto& s : services)
        if (s.uuid == u) svc = &s;
      if (!svc) { r.resp = RESP_SERVICE_NOT_FOUND; break; }
      putUuid(r.body, u);
      for (auto& c : svc->chars) {
        putUuid(r.body, c.uuid);
        r.body.push_back(c.props);
      }
      break;
    }
    case MSG_READ: {
      if (!uuidAt(req.body, 0, u)) { r.resp = RESP_UNEXPECTED; break; }
      const Characteristic* c = find(services, u);
      if (!c) { r.resp = RESP_CHARACTERISTIC_NOT_FOUND; break; }
      std::string v;
      if (!(c->props & PROP_READ) || !h.read || !h.read(u, v)) { r.resp = RESP_NOT_SUPPORTED; break; }
      putUuid(r.body, u);
      r.body.insert(r.body.end(), v.begin(), v.end());
      break;
    }
    case MSG_WRITE: {
      if (!uuidAt(req.body, 0, u) || req.body.size() <= 16) { r.resp = RESP_UNEXPECTED; break; }
      const Characteristic* c = find(services, u);
      if (!c) { r.resp = RESP_CHARACTERISTIC_NOT_FOUND; break; }
      if (!(c->props & PROP_WRITE)) { r.resp = RESP_NOT_SUPPORTED; break; }
      std::vector<uint8_t> reply;
      if (h.write) h.write(u, req.body.data() + 16, req.body.size() - 16, reply);
      putUuid(r.body, u);
      r.body.insert(r.body.end(), reply.begin(), reply.end());
      break;
    }
    case MSG_ENABLE_NOTIFICATIONS: {
      if (!uuidAt(req.body, 0, u)) { r.resp = RESP_UNEXPECTED; break; }
      const Characteristic* c = find(services, u);
      if (!c) { r.resp = RESP_CHARACTERISTIC_NOT_FOUND; break; }
      if (!(c->props & (PROP_NOTIFY | PROP_INDICATE))) { r.resp = RESP_NOT_SUPPORTED; break; }
      bool on = req.body.size() > 16 ? req.body[16] != 0 : true;
      if (h.subscribe) h.subscribe(u, on);
      putUuid(r.body, u);
      break;
    }
    case MSG_UNKNOWN_07:
      break;
    default:
      r.resp = RESP_UNKNOWN_MESSAGE;
  }
  if (r.resp != RESP_OK) r.body.clear();
  return r;
}

Packet notification(uint16_t uuid16, const uint8_t* data, size_t len) {
  Packet p;
  p.msg = MSG_NOTIFICATION;
  putUuid(p.body, uuid16);
  p.body.insert(p.body.end(), data, data + len);
  return p;
}

}  // namespace dircon
