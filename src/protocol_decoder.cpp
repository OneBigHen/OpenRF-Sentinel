#include <Arduino.h>
#include "protocol_decoder.h"


namespace {
constexpr uint16_t MIN_PULSE_US = 80;
constexpr uint16_t MAX_DATA_PULSE_US = 5000;
constexpr uint8_t MAX_CANDIDATES = 16;
constexpr uint8_t MIN_BINARY_BITS = 8;
constexpr uint8_t MAX_BINARY_BITS = 64;
constexpr uint8_t MIN_TRITS = 4;
constexpr uint8_t MAX_TRITS = 32;
constexpr uint16_t MAX_NORMALIZED_PULSES = 600;

struct Centers { float shortUs = 0; float longUs = 0; bool valid = false; };
struct Candidate {
  OpenRfProtocol protocol = OpenRfProtocol::UNKNOWN;
  uint8_t symbols = 0;
  uint64_t code = 0;
  uint8_t quality = 0;
};

uint32_t width(const int16_t p) {
  return static_cast<uint32_t>(abs(static_cast<int32_t>(p)));
}

Centers estimateCenters(const int16_t* p, uint16_t count) {
  uint32_t minV = UINT32_MAX, maxV = 0;
  uint16_t usable = 0;
  for (uint16_t i = 0; i < count; i++) {
    const uint32_t v = width(p[i]);
    if (v < MIN_PULSE_US || v > MAX_DATA_PULSE_US) continue;
    minV = min(minV, v); maxV = max(maxV, v); usable++;
  }
  if (usable < 12 || minV == UINT32_MAX || maxV < minV * 18UL / 10UL) return {};
  float a = static_cast<float>(minV), b = static_cast<float>(maxV);
  for (uint8_t pass = 0; pass < 8; pass++) {
    float sumA = 0, sumB = 0; uint16_t nA = 0, nB = 0;
    for (uint16_t i = 0; i < count; i++) {
      const uint32_t v = width(p[i]);
      if (v < MIN_PULSE_US || v > MAX_DATA_PULSE_US) continue;
      if (fabsf(v - a) <= fabsf(v - b)) { sumA += v; nA++; }
      else { sumB += v; nB++; }
    }
    if (!nA || !nB) return {};
    a = sumA / nA; b = sumB / nB;
  }
  if (a > b) { const float t = a; a = b; b = t; }
  const float ratio = b / a;
  if (ratio < 1.7F || ratio > 5.5F) return {};
  Centers c; c.shortUs = a; c.longUs = b; c.valid = true; return c;
}


bool classifyPulse(uint32_t value, const Centers& c, bool& isLong, float& error) {
  const float es = fabsf(value - c.shortUs) / c.shortUs;
  const float el = fabsf(value - c.longUs) / c.longUs;
  if (es <= el && es <= 0.42F) { isLong = false; error = es; return true; }
  if (el < es && el <= 0.42F) { isLong = true; error = el; return true; }
  return false;
}

bool decodeBinarySegment(const int16_t* p, uint16_t start, uint16_t end,
                         const Centers& c, Candidate& out) {
  while (start < end && p[start] < 0) start++;
  const uint16_t n = end > start ? end - start : 0;
  if (n < MIN_BINARY_BITS * 2 || n > MAX_BINARY_BITS * 2 + 2) return false;
  const uint16_t pairCount = n / 2;
  if (pairCount < MIN_BINARY_BITS || pairCount > MAX_BINARY_BITS) return false;

  uint64_t code = 0; float totalError = 0; uint8_t bits = 0;
  for (uint16_t i = 0; i + 1 < n && bits < MAX_BINARY_BITS; i += 2) {
    if (!(p[start + i] > 0 && p[start + i + 1] < 0)) return false;
    bool aLong = false, bLong = false; float ea = 0, eb = 0;
    if (!classifyPulse(width(p[start+i]), c, aLong, ea) ||
        !classifyPulse(width(p[start+i+1]), c, bLong, eb) || aLong == bLong) return false;
    code = (code << 1) | (aLong && !bLong ? 1ULL : 0ULL);
    totalError += ea + eb; bits++;
  }
  if (bits < MIN_BINARY_BITS) return false;
  const float meanError = totalError / (bits * 2.0F);
  const int q = static_cast<int>(100.0F - meanError * 100.0F);
  if (q < 72) return false;
  out.protocol = OpenRfProtocol::EV1527_PRINCETON;
  out.symbols = bits; out.code = code; out.quality = static_cast<uint8_t>(constrain(q, 0, 100));
  return true;
}

bool decodeTriStateSegment(const int16_t* p, uint16_t start, uint16_t end,
                           const Centers& c, Candidate& out) {
  while (start < end && p[start] < 0) start++;
  const uint16_t n = end > start ? end - start : 0;
  if (n < MIN_TRITS * 4 || n > MAX_TRITS * 4 + 3) return false;
  const uint8_t trits = n / 4;
  if (trits < MIN_TRITS || trits > MAX_TRITS) return false;

  uint64_t code = 0; float totalError = 0;
  for (uint8_t t = 0; t < trits; t++) {
    const uint16_t i = start + t * 4;
    if (!(p[i] > 0 && p[i+1] < 0 && p[i+2] > 0 && p[i+3] < 0)) return false;
    bool l[4]; float e[4];
    for (uint8_t k = 0; k < 4; k++) if (!classifyPulse(width(p[i+k]), c, l[k], e[k])) return false;
    uint8_t symbol;
    if (!l[0] && l[1] && !l[2] && l[3]) symbol = 0;       // 0
    else if (l[0] && !l[1] && l[2] && !l[3]) symbol = 1;  // 1
    else if (!l[0] && l[1] && l[2] && !l[3]) symbol = 2;  // floating
    else return false;
    code = code * 3ULL + symbol;
    totalError += e[0] + e[1] + e[2] + e[3];
  }
  const float meanError = totalError / (trits * 4.0F);
  const int q = static_cast<int>(100.0F - meanError * 100.0F);
  if (q < 72) return false;
  out.protocol = OpenRfProtocol::PT2262;
  out.symbols = trits; out.code = code; out.quality = static_cast<uint8_t>(constrain(q, 0, 100));
  return true;
}

void addCandidate(Candidate* list, uint8_t& count, const Candidate& c) {
  if (count < MAX_CANDIDATES) list[count++] = c;
}
} // namespace

bool decode2gigSegment(const int16_t* p, uint16_t start, uint16_t end,
                       const Centers& /*c*/, Candidate& out) {
  // Honeywell/2GIG is raw PCM at roughly one 136 us half-bit. The recorded
  // edge widths contain accumulated ISR jitter, so resample the waveform on
  // a uniform half-bit clock before looking for the raw 0x555556 preamble.
  constexpr uint16_t MAX_UNITS = 512;
  constexpr uint8_t RAW_PREAMBLE_BITS = 24;
  constexpr uint8_t DATA_BITS = 48;
  constexpr uint8_t RAW_DATA_BITS = DATA_BITS * 2;
  // Close-range CC1101 captures can corrupt several alternating preamble
  // half-bits while leaving the Manchester payload intact. The channel and
  // CRC below remain the acceptance gate, so a wider preamble search recovers
  // those packets without admitting unchecked data.
  constexpr uint8_t MAX_PREAMBLE_ERRORS = 10;
  constexpr uint8_t MAX_UNKNOWN_BITS = 7;
  constexpr uint8_t STRICT_PREAMBLE_ERRORS = 3;
  constexpr uint8_t MAX_RECOVERY_CODES = 4;
  constexpr uint8_t rawPreamble[RAW_PREAMBLE_BITS] = {
      0,1,0,1,0,1,0,1, 0,1,0,1,0,1,0,1, 0,1,0,1,0,1,1,0};

  uint32_t durationUs = 0;
  for (uint16_t i = start; i < end; i++) durationUs += width(p[i]);
  if (durationUs < 15000 || durationUs > 40000) return false;

  // The capture can contain a second short class from merged/noisy edges
  // (roughly 82-121 us). Do not let that class narrow the Manchester clock
  // search; valid 2GIG half-bits remain around 136-150 us.
  const int baseStart = 110;
  const int baseEnd = 170;

  auto crc16 = [](const uint8_t* data, uint8_t length, uint16_t polynomial) {
    uint16_t crc = 0;
    for (uint8_t i = 0; i < length; i++) {
      crc ^= static_cast<uint16_t>(data[i]) << 8;
      for (uint8_t bit = 0; bit < 8; bit++)
        crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ polynomial) : static_cast<uint16_t>(crc << 1);
    }
    return crc;
  };

  uint8_t levels[MAX_UNITS];
  struct RecoveryCode {
    uint64_t code = 0;
    int lastBaseUs = 0;
    int lastPhaseUs = -1;
    uint8_t distinctClocks = 0;
    uint8_t stableSamples = 0;
  } recovery[MAX_RECOVERY_CODES];
  uint8_t recoveryCount = 0;
  for (int baseUs = baseStart; baseUs <= baseEnd; baseUs++) {
    for (int phaseUs = 0; phaseUs < baseUs; phaseUs += 2) {
      uint16_t units = 0;
      uint16_t pulse = start;
      uint32_t pulseEndUs = width(p[pulse]);
      for (uint32_t sampleUs = static_cast<uint32_t>(phaseUs);
           sampleUs < durationUs && units < MAX_UNITS; sampleUs += baseUs) {
        while (pulse < end && sampleUs >= pulseEndUs) {
          pulse++;
          if (pulse < end) pulseEndUs += width(p[pulse]);
        }
        if (pulse >= end) break;
        levels[units++] = p[pulse] > 0 ? 1 : 0;
      }
      if (units < RAW_PREAMBLE_BITS + RAW_DATA_BITS) continue;

      for (uint16_t offset = 0; offset + RAW_PREAMBLE_BITS + RAW_DATA_BITS <= units; offset++) {
        for (uint8_t inverted = 0; inverted < 2; inverted++) {
          uint8_t preambleErrors = 0;
          for (uint8_t bit = 0; bit < RAW_PREAMBLE_BITS; bit++)
            if ((levels[offset + bit] ^ inverted) != rawPreamble[bit]) preambleErrors++;
          if (preambleErrors > MAX_PREAMBLE_ERRORS) continue;

          uint8_t bits[DATA_BITS] = {};
          uint8_t unknownBits[MAX_UNKNOWN_BITS] = {};
          uint8_t unknownCount = 0;
          for (uint8_t bit = 0; bit < DATA_BITS; bit++) {
            const uint16_t rawBit = offset + RAW_PREAMBLE_BITS + bit * 2;
            const uint8_t a = levels[rawBit] ^ inverted;
            const uint8_t b = levels[rawBit + 1] ^ inverted;
            if (a == b) {
              if (unknownCount >= MAX_UNKNOWN_BITS) { unknownCount++; break; }
              unknownBits[unknownCount++] = bit;
            } else {
              bits[bit] = (a == 0 && b == 1) ? 1 : 0;
            }
          }
          if (unknownCount > MAX_UNKNOWN_BITS) continue;

          for (uint16_t assignment = 0; assignment < (1U << unknownCount); assignment++) {
            uint8_t bytes[6] = {};
            for (uint8_t bit = 0; bit < DATA_BITS; bit++) {
              uint8_t value = bits[bit];
              for (uint8_t unknown = 0; unknown < unknownCount; unknown++) {
                if (unknownBits[unknown] == bit) {
                  value = (assignment >> unknown) & 1U;
                  break;
                }
              }
              bytes[bit / 8] = static_cast<uint8_t>((bytes[bit / 8] << 1) | value);
            }
            const uint8_t channel = bytes[0] >> 4;
            if (!(channel == 0x2 || channel == 0x4 || channel == 0x8 || channel == 0x9 ||
                  channel == 0xA || channel == 0xC)) continue;
            const uint16_t received = static_cast<uint16_t>(bytes[4] << 8 | bytes[5]);
            if (received == 0 && bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0) continue;
            const uint16_t polynomial = channel == 0x8 ? 0x8005 : 0x8050;
            if (received != crc16(bytes, 4, polynomial)) continue;

            uint64_t code = 0;
            for (uint8_t byte : bytes) code = (code << 8) | byte;
            if (preambleErrors <= STRICT_PREAMBLE_ERRORS) {
              out.protocol = OpenRfProtocol::GIG_2G;
              out.symbols = 64;
              out.code = code;
              out.quality = 98;
              return true;
            }

            // A relaxed preamble is only accepted when two distinct clock
            // widths independently recover the same CRC-valid packet. This
            // handles AGC-damaged preambles without turning the large timing
            // search into a source of random CRC coincidences.
            uint8_t recoveryIndex = recoveryCount;
            for (uint8_t i = 0; i < recoveryCount; i++) {
              if (recovery[i].code == code) { recoveryIndex = i; break; }
            }
            if (recoveryIndex == recoveryCount) {
              if (recoveryCount >= MAX_RECOVERY_CODES) continue;
              recovery[recoveryCount].code = code;
              recovery[recoveryCount].lastBaseUs = baseUs;
              recovery[recoveryCount].lastPhaseUs = phaseUs;
              recovery[recoveryCount].distinctClocks = 1;
              recovery[recoveryCount].stableSamples = 1;
              recoveryIndex = recoveryCount++;
            } else {
              if (recovery[recoveryIndex].lastBaseUs != baseUs) {
                recovery[recoveryIndex].lastBaseUs = baseUs;
                recovery[recoveryIndex].distinctClocks++;
              }
              if (recovery[recoveryIndex].lastPhaseUs != phaseUs) {
                recovery[recoveryIndex].lastPhaseUs = phaseUs;
                recovery[recoveryIndex].stableSamples++;
              }
            }
            if (recovery[recoveryIndex].distinctClocks >= 2 ||
                recovery[recoveryIndex].stableSamples >= 8) {
              out.protocol = OpenRfProtocol::GIG_2G;
              out.symbols = 64;
              out.code = code;
              out.quality = 94;
              return true;
            }
          }
        }
      }
    }
  }
  return false;
}

const char* protocolName(OpenRfProtocol protocol) {
  switch (protocol) {
    case OpenRfProtocol::EV1527_PRINCETON: return "EV1527/Princeton";
    case OpenRfProtocol::PT2262: return "PT2262";
    case OpenRfProtocol::GIG_2G: return "2GIG";
    default: return "Unknown";
  }
}

bool protocolProvidesStrongIntegrity(const ProtocolDecodeResult& decoded) {
  // The legacy 345 MHz format includes a channel-specific CRC-16. Generic
  // pulse-shape heuristics are useful for unknown remotes, but must not veto
  // a packet that passed this stronger protocol-level integrity check.
  return decoded.valid && decoded.protocol == OpenRfProtocol::GIG_2G;
}

ProtocolDecodeResult protocolDecode(const int16_t* pulses, uint16_t count) {
  ProtocolDecodeResult result;
  if (!pulses || count < 16) return result;
  // GDO CHANGE interrupts can report a same-level edge during AGC/noise.
  // Reconstruct the PCM run stream before protocol decoding; otherwise a
  // leading high run may be split into several false pulses and shift the
  // Manchester preamble alignment.
  int16_t normalized[MAX_NORMALIZED_PULSES];
  uint16_t normalizedCount = 0;
  if (count <= MAX_NORMALIZED_PULSES) {
    for (uint16_t i = 0; i < count; i++) {
      if (normalizedCount && ((normalized[normalizedCount - 1] > 0) == (pulses[i] > 0))) {
        const int32_t joined = static_cast<int32_t>(normalized[normalizedCount - 1]) + pulses[i];
        const int32_t bounded = joined < -32768 ? -32768 : (joined > 32767 ? 32767 : joined);
        normalized[normalizedCount - 1] = static_cast<int16_t>(bounded);
      } else {
        normalized[normalizedCount++] = pulses[i];
      }
    }
    pulses = normalized;
    count = normalizedCount;
  }
  const Centers centers = estimateCenters(pulses, count);
  // 2GIG is sampled as raw PCM and does not use the generic two-cluster
  // estimate. Leading/trailing AGC noise must not prevent a CRC-valid row
  // from being attempted merely because the capture-wide clusters are poor.
  const uint32_t gapThreshold = centers.valid
      ? max(static_cast<uint32_t>(4500),
            static_cast<uint32_t>(centers.longUs * 4.5F))
      : static_cast<uint32_t>(4500);
  Candidate candidates[MAX_CANDIDATES]; uint8_t candidateCount = 0;
  uint16_t segmentStart = 0;
  for (uint16_t i = 0; i <= count; i++) {
    const bool boundary = i == count || width(pulses[i]) >= gapThreshold;
    if (!boundary) continue;
    if (i > segmentStart + 7) {
      Candidate c;
      if (centers.valid && decodeTriStateSegment(pulses, segmentStart, i, centers, c))
        addCandidate(candidates, candidateCount, c);
      c = Candidate{};
      if (centers.valid && decodeBinarySegment(pulses, segmentStart, i, centers, c))
        addCandidate(candidates, candidateCount, c);
      c = Candidate{};
      if (decode2gigSegment(pulses, segmentStart, i, centers, c)) addCandidate(candidates, candidateCount, c);
    }
    segmentStart = i + 1;
  }
  if (!candidateCount) {
    Candidate c;
    if (centers.valid && decodeTriStateSegment(pulses, 0, count, centers, c))
      addCandidate(candidates, candidateCount, c);
    c = Candidate{};
    if (centers.valid && decodeBinarySegment(pulses, 0, count, centers, c))
      addCandidate(candidates, candidateCount, c);
    c = Candidate{};
    if (decode2gigSegment(pulses, 0, count, centers, c)) addCandidate(candidates, candidateCount, c);
  }
  if (!candidateCount) return result;

  uint8_t bestIndex = 0, bestRepeats = 1;
  for (uint8_t i = 0; i < candidateCount; i++) {
    uint8_t repeats = 1;
    for (uint8_t j = i + 1; j < candidateCount; j++) {
      if (candidates[i].protocol == candidates[j].protocol &&
          candidates[i].symbols == candidates[j].symbols &&
          candidates[i].code == candidates[j].code) repeats++;
    }
    if (repeats > bestRepeats || (repeats == bestRepeats && candidates[i].quality > candidates[bestIndex].quality)) {
      bestRepeats = repeats; bestIndex = i;
    }
  }
  const Candidate& best = candidates[bestIndex];
  // A repeated exact code is preferred. A single pristine frame is accepted as fallback.
  if (bestRepeats < 2 && best.quality < 92) return result;
  result.valid = true;
  result.protocol = best.protocol;
  result.symbolCount = best.symbols;
  result.code = best.code;
  result.pulseLengthUs = static_cast<uint16_t>((centers.shortUs + 0.5F));
  result.repeats = bestRepeats;
  result.quality = best.quality;
  return result;
}
