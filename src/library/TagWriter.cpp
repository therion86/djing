#include "TagWriter.h"
#include "core/Text.h"
#include <cstring>
#include <string>
#include <vector>

namespace dj::tagfile
{
namespace
{
using Bytes = std::string;      // Rohdaten
struct Problem { juce::String text; };

std::uint32_t be (const Bytes& d, size_t at, int n = 4) { std::uint32_t v = 0; for (int i = 0; i < n; ++i) v = (v << 8) | (std::uint8_t) d.at (at + (size_t) i); return v; }
std::uint32_t le (const Bytes& d, size_t at)            { std::uint32_t v = 0; for (int i = 3; i >= 0; --i) v = (v << 8) | (std::uint8_t) d.at (at + (size_t) i); return v; }
std::uint32_t syncsafe (const Bytes& d, size_t at)      { std::uint32_t v = 0; for (int i = 0; i < 4; ++i) v = (v << 7) | ((std::uint8_t) d.at (at + (size_t) i) & 127); return v; }
Bytes putBe (std::uint32_t v, int n = 4)                { Bytes b; for (int i = n - 1; i >= 0; --i) b += (char) (v >> (i * 8)); return b; }
Bytes putLe (std::uint32_t v)                           { Bytes b; for (int i = 0; i < 4; ++i) b += (char) (v >> (i * 8)); return b; }
Bytes putSyncsafe (std::uint32_t v)                     { Bytes b; for (int i = 3; i >= 0; --i) b += (char) ((v >> (i * 7)) & 127); return b; }

// Teil von d, geprüft: Unsinnige Längen in beschädigten Dateien führen zur Ablehnung.
Bytes part (const Bytes& d, size_t at, size_t length)
{
    if (at > d.size() || length > d.size() - at) throw Problem { T8 ("Die Tags in der Datei sind beschädigt") };
    return d.substr (at, length);
}

bool isLatin (const juce::String& s) { for (auto p = s.getCharPointer(); ! p.isEmpty();) { const auto c = p.getAndAdvance(); if (c > 255 || (c >= 128 && c < 160)) return false; } return true; }
Bytes toLatin (const juce::String& s) { Bytes b; for (auto p = s.getCharPointer(); ! p.isEmpty();) { const auto c = p.getAndAdvance(); b += c > 255 || (c >= 128 && c < 160) ? '?' : (char) c; } return b; }
Bytes toUtf8 (const juce::String& s)  { return s.toStdString(); }
juce::String fromLatin (const Bytes& b) { juce::String s; for (char c : b) { if (c == 0) break; s << juce::String::charToString ((juce::juce_wchar) (std::uint8_t) c); } return s; }
juce::String fromAny (const Bytes& b)
{
    const auto text = b.substr (0, b.find ('\0'));
    return juce::CharPointer_UTF8::isValidString (text.data(), (int) text.size()) ? juce::String::fromUTF8 (text.data(), (int) text.size()) : fromLatin (text);
}

//============================================================================== ID3v2
const char* const frameIds[2][numFields] { { "TT2", "TP1", "TAL", "TCO" }, { "TIT2", "TPE1", "TALB", "TCON" } };

struct Id3
{
    struct Frame { Bytes id, raw; size_t header = 0; };     // raw: Kopf und Inhalt, unverändert
    int version = 3;
    std::uint8_t flags = 0;
    size_t oldSize = 0;                                     // gesamte Länge in der Datei; 0 = kein Tag
    std::vector<Frame> frames;
};

bool isFrameId (const Bytes& d, size_t at, int n)
{
    if (at + (size_t) n > d.size()) return false;
    for (int i = 0; i < n; ++i) if (const char c = d[at + (size_t) i]; ! ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (i == n - 1 && c == ' '))) return false;
    return true;
}

Id3 parseId3 (const Bytes& d, size_t at)
{
    Id3 t;
    if (d.compare (at, 3, "ID3") != 0 || d.size() < at + 10) return t;
    t.version = (std::uint8_t) d[at + 3];
    t.flags = (std::uint8_t) d[at + 5];
    if (t.version < 2 || t.version > 4) throw Problem { T8 ("Unbekannte Fassung der ID3-Tags") };
    auto body = part (d, at + 10, syncsafe (d, at + 6));
    t.oldSize = 10 + body.size() + (t.version == 4 && (t.flags & 0x10) != 0 ? 10 : 0);
    if (t.version < 4 && (t.flags & 0x80) != 0)             // ganze Tags mit Füllbytes: hier auflösen, ohne sie schreiben
    {
        Bytes plain;
        for (size_t i = 0; i < body.size(); ++i) { plain += body[i]; if (body[i] == '\xff' && i + 1 < body.size() && body[i + 1] == 0) ++i; }
        body = plain;
    }
    if (t.version == 2 && (t.flags & 0x40) != 0) throw Problem { T8 ("Komprimierte ID3-Tags kann Djing nicht ändern") };
    size_t p = 0;
    if (t.version > 2 && (t.flags & 0x40) != 0)             // erweiterter Kopf: nur Prüfsumme und Länge, wird weggelassen
        p = t.version == 3 ? 4 + be (body, 0) : syncsafe (body, 0);
    const int idLength = t.version == 2 ? 3 : 4;
    const size_t header = t.version == 2 ? 6 : 10;
    const auto ends = [&] (size_t q) { return q == body.size() || (q < body.size() && (body[q] == 0 || (q + header <= body.size() && isFrameId (body, q, idLength)))); };
    while (p + header <= body.size() && body[p] != 0)
    {
        if (! isFrameId (body, p, idLength)) throw Problem { T8 ("Die Tags in der Datei sind beschädigt") };
        size_t size = t.version == 2 ? be (body, p + 3, 3) : be (body, p + 4);
        // Manche Programme (altes iTunes) schreiben in 2.4 die Länge ohne die vorgeschriebene Kodierung.
        if (t.version == 4)
            if (const size_t proper = syncsafe (body, p + 4); (be (body, p + 4) & 0x80808080u) == 0 && (ends (p + header + proper) || ! ends (p + header + size))) size = proper;
        t.frames.push_back ({ body.substr (p, (size_t) idLength), part (body, p, header + size), header });
        if (t.version == 4) t.frames.back().raw.replace (4, 4, putSyncsafe ((std::uint32_t) size));
        p += header + size;
    }
    return t;
}

Bytes textFrame (int version, Field field, const juce::String& value)
{
    Bytes content;
    if (version == 4) content = "\x03" + toUtf8 (value);
    else if (isLatin (value)) content = Bytes (1, '\0') + toLatin (value);
    else
    {
        content = "\x01\xff\xfe";
        const auto utf16 = value.toUTF16();
        for (const auto* c = utf16.getAddress(); *c != 0; ++c) { content += (char) (*c & 255); content += (char) ((std::uint16_t) *c >> 8); }
    }
    const auto size = (std::uint32_t) content.size();
    return Bytes (frameIds[version > 2][field]) + (version == 2 ? putBe (size, 3) : version == 3 ? putBe (size) + Bytes (2, '\0') : putSyncsafe (size) + Bytes (2, '\0')) + content;
}

Bytes buildId3 (const Id3& t, const Changes& changes, bool keepSize)
{
    Bytes frames;
    std::array<bool, numFields> written {};
    for (auto& f : t.frames)
    {
        int field = 0;
        while (field < numFields && ! (changes[(size_t) field].has_value() && f.id == frameIds[t.version > 2][field])) ++field;
        if (field == numFields) { frames += f.raw; continue; }
        if (! std::exchange (written[(size_t) field], true) && changes[(size_t) field]->isNotEmpty())
            frames += textFrame (t.version, (Field) field, *changes[(size_t) field]);
    }
    for (int i = 0; i < numFields; ++i)
        if (! written[(size_t) i] && changes[(size_t) i].has_value() && changes[(size_t) i]->isNotEmpty())
            frames += textFrame (t.version, (Field) i, *changes[(size_t) i]);
    // Reicht der alte Platz samt Füllung, bleibt die Datei gleich lang.
    const size_t space = keepSize && frames.size() + 10 <= t.oldSize ? t.oldSize - 10 : frames.size() + (keepSize ? 2048 : 0);
    frames.resize (space, '\0');
    if (space >= (1u << 28)) throw Problem { T8 ("Die Tags sind zu groß") };
    const auto keptFlags = t.version == 4 ? t.flags & 0xa0 : t.flags & 0x20;
    return Bytes ("ID3") + (char) t.version + '\0' + (char) keptFlags + putSyncsafe ((std::uint32_t) space) + frames;
}

Values valuesOf (const Id3& t)
{
    Values v;
    for (auto& f : t.frames)
        for (int i = 0; i < numFields; ++i)
        {
            if (f.id != frameIds[t.version > 2][i] || v[(size_t) i].isNotEmpty() || f.raw.size() <= f.header + 1) continue;
            const char encoding = f.raw[f.header];
            const auto text = f.raw.substr (f.header + 1);
            juce::String s;
            if (encoding == 1 || encoding == 2)
            {
                bool big = encoding == 2;
                for (size_t p = 0; p + 1 < text.size(); p += 2)
                {
                    const auto a = (std::uint8_t) text[p], b = (std::uint8_t) text[p + 1];
                    if (p == 0 && ((a == 0xff && b == 0xfe) || (a == 0xfe && b == 0xff))) { big = a == 0xfe; continue; }
                    std::uint32_t c = big ? (std::uint32_t) (a << 8 | b) : (std::uint32_t) (b << 8 | a);
                    if (c == 0) break;
                    if (c >= 0xd800 && c < 0xdc00 && p + 3 < text.size())
                    {
                        const auto x = (std::uint8_t) text[p + 2], y = (std::uint8_t) text[p + 3];
                        c = 0x10000 + ((c - 0xd800) << 10) + ((big ? (std::uint32_t) (x << 8 | y) : (std::uint32_t) (y << 8 | x)) - 0xdc00);
                        p += 2;
                    }
                    s << juce::String::charToString ((juce::juce_wchar) c);
                }
            }
            else s = encoding == 3 ? fromAny (text) : fromLatin (text);
            v[(size_t) i] = s.trim();
        }
    return v;
}

//============================================================================== MP3
Bytes rewriteMp3 (const Bytes& d, const Changes& changes)
{
    auto t = parseId3 (d, 0);
    auto rest = d.substr (t.oldSize);
    // Ältere Tags am Dateiende: 30 Zeichen je Feld, damit andere Programme nichts Veraltetes zeigen.
    if (rest.size() >= 128 && rest.compare (rest.size() - 128, 3, "TAG") == 0)
    {
        const auto at = rest.size() - 128;
        // Gab es nur diese, verdeckt der neue Tag am Anfang sie: alle Angaben mitnehmen.
        if (t.oldSize == 0)
        {
            const auto add = [&t] (const char* id, const Bytes& content) { t.frames.push_back ({ id, Bytes (id) + putBe ((std::uint32_t) content.size()) + Bytes (2, '\0') + content, 10 }); };
            const auto old = [&] (int offset, int length) { return toLatin (fromLatin (rest.substr (at + (size_t) offset, (size_t) length)).trim()); };
            for (const auto& [id, offset, length] : { std::tuple { "TIT2", 3, 30 }, { "TPE1", 33, 30 }, { "TALB", 63, 30 }, { "TYER", 93, 4 } })
                if (const auto text = old (offset, length); ! text.empty()) add (id, Bytes (1, '\0') + text);
            if (const auto text = old (97, 30); ! text.empty()) add ("COMM", Bytes (1, '\0') + "eng" + '\0' + text);
            if (rest[at + 125] == 0 && rest[at + 126] != 0) add ("TRCK", Bytes (1, '\0') + std::to_string ((std::uint8_t) rest[at + 126]));
            if (const auto number = (std::uint8_t) rest[at + 127]; number < 192) add ("TCON", Bytes (1, '\0') + "(" + std::to_string (number) + ")");
        }
        for (const auto& [field, offset] : { std::pair { title, 3 }, { artist, 33 }, { album, 63 } })
            if (changes[field].has_value())
            {
                auto text = toLatin (*changes[field]).substr (0, 30);
                text.resize (30, '\0');
                rest.replace (at + (size_t) offset, 30, text);
            }
        if (changes[genre].has_value()) rest[at + 127] = '\xff';
    }
    return buildId3 (t, changes, true) + rest;
}

//============================================================================== WAV und AIFF
struct Chunk { Bytes id, data; };

struct Container
{
    bool wav = false;
    Bytes type;                     // WAVE, AIFF oder AIFC
    std::vector<Chunk> chunks;
};

Container parseContainer (const Bytes& d)
{
    Container c;
    c.wav = d.compare (0, 4, "RIFF") == 0;
    if (d.size() < 12 || (! c.wav && d.compare (0, 4, "FORM") != 0)) throw Problem { T8 ("Diesen Dateiaufbau kann Djing nicht ändern") };
    c.type = d.substr (8, 4);
    for (size_t p = 12; p + 8 <= d.size();)
    {
        const size_t size = c.wav ? le (d, p + 4) : be (d, p + 4);
        // Bei abgebrochenen Aufnahmen stimmt die Länge oft nicht. Solche Dateien bleiben, wie sie sind.
        c.chunks.push_back ({ d.substr (p, 4), part (d, p + 8, size) });
        p += 8 + size + (size & 1);
    }
    return c;
}

bool isId3Chunk (const Bytes& id) { return id == "id3 " || id == "ID3 "; }
const char* const infoIds[numFields] { "INAM", "IART", "IPRD", "IGNR" };

Bytes rewriteContainer (const Bytes& d, const Changes& changes)
{
    auto c = parseContainer (d);
    bool found = false;
    for (auto& chunk : c.chunks)
        if (isId3Chunk (chunk.id) && ! std::exchange (found, true))
            chunk.data = buildId3 (parseId3 (chunk.data, 0), changes, false);
    // Kürzere Zweitangaben des Formats: mitändern, wo es sie schon gibt.
    for (auto& chunk : c.chunks)
        if (c.wav && chunk.id == "LIST" && chunk.data.compare (0, 4, "INFO") == 0)
        {
            Bytes info = "INFO";
            for (size_t p = 4; p + 8 <= chunk.data.size();)
            {
                const size_t size = le (chunk.data, p + 4);
                const auto id = chunk.data.substr (p, 4);
                auto data = part (chunk.data, p + 8, size);
                bool keep = true;
                for (size_t i = 0; i < numFields; ++i)
                    if (changes[i].has_value() && id == infoIds[i])
                    {
                        keep = changes[i]->isNotEmpty() && isLatin (*changes[i]);
                        data = toLatin (*changes[i]) + '\0';
                    }
                if (keep) info += id + putLe ((std::uint32_t) data.size()) + data + Bytes (data.size() & 1, '\0');
                p += 8 + size + (size & 1);
            }
            chunk.data = info;
        }
    if (! c.wav)
        std::erase_if (c.chunks, [&] (auto& chunk) { return (chunk.id == "NAME" && changes[title].has_value()) || (chunk.id == "AUTH" && changes[artist].has_value()); });
    if (! found) c.chunks.push_back ({ c.wav ? "id3 " : "ID3 ", buildId3 ({}, changes, false) });

    Bytes body = c.type;
    for (auto& chunk : c.chunks)
    {
        const auto size = (std::uint32_t) chunk.data.size();
        body += chunk.id + (c.wav ? putLe (size) : putBe (size)) + chunk.data + Bytes (size & 1, '\0');
    }
    return Bytes (c.wav ? "RIFF" : "FORM") + (c.wav ? putLe ((std::uint32_t) body.size()) : putBe ((std::uint32_t) body.size())) + body;
}

//============================================================================== OGG Vorbis
std::uint32_t oggSum (const Bytes& page)
{
    std::uint32_t crc = 0;
    for (char byte : page)
    {
        crc ^= (std::uint32_t) (std::uint8_t) byte << 24;
        for (int i = 0; i < 8; ++i) crc = (crc & 0x80000000u) != 0 ? (crc << 1) ^ 0x04c11db7u : crc << 1;
    }
    return crc;
}

Bytes rewriteComments (const Bytes& packet, const Changes& changes)
{
    static const char* const names[numFields] { "TITLE", "ARTIST", "ALBUM", "GENRE" };
    if (packet.compare (0, 7, "\x03vorbis") != 0) throw Problem { T8 ("Djing kann nur Tags in OGG Vorbis ändern") };
    size_t p = 7;
    const auto next = [&] { const auto text = part (packet, p + 4, le (packet, p)); p += 4 + text.size(); return text; };
    const auto vendor = next();
    const auto count = le (packet, p);
    p += 4;
    std::vector<Bytes> list;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto text = next();
        const auto name = juce::String (text.substr (0, text.find ('='))).toUpperCase();
        bool replaced = false;
        for (size_t f = 0; f < numFields; ++f) replaced = replaced || (changes[f].has_value() && name == names[f]);
        if (! replaced) list.push_back (text);
    }
    for (size_t f = 0; f < numFields; ++f)
        if (changes[f].has_value() && changes[f]->isNotEmpty()) list.push_back (Bytes (names[f]) + "=" + toUtf8 (*changes[f]));
    Bytes out = "\x03vorbis" + putLe ((std::uint32_t) vendor.size()) + vendor + putLe ((std::uint32_t) list.size());
    for (auto& text : list) out += putLe ((std::uint32_t) text.size()) + text;
    return out + '\x01';
}

Bytes rewriteOgg (const Bytes& d, const Changes& changes)
{
    struct Page { size_t at, header, size; };
    std::vector<Page> pages;
    for (size_t p = 0; p < d.size();)
    {
        if (d.compare (p, 4, "OggS") != 0 || p + 27 > d.size()) throw Problem { T8 ("Diesen Dateiaufbau kann Djing nicht ändern") };
        const size_t segments = (std::uint8_t) d[p + 26];
        size_t body = 0;
        const auto table = part (d, p + 27, segments);
        for (char s : table) body += (std::uint8_t) s;
        part (d, p + 27 + segments, body);
        pages.push_back ({ p, 27 + segments, 27 + segments + body });
        if (le (d, p + 14) != le (d, pages[0].at + 14)) throw Problem { T8 ("OGG-Dateien mit mehreren Spuren kann Djing nicht ändern") };
        p += pages.back().size;
    }
    // Seite 0: Kennung. Danach Kommentare und Kodiertabellen; der Ton beginnt immer auf einer neuen Seite.
    std::vector<Bytes> packets (1);
    size_t page = 1;
    for (; page < pages.size() && packets.size() < 3; ++page)
    {
        const auto& g = pages[page];
        size_t at = g.at + g.header;
        for (size_t s = 27; s < g.header; ++s)
        {
            const size_t n = (std::uint8_t) d[g.at + s];
            packets.back() += d.substr (at, n);
            at += n;
            if (n < 255) packets.emplace_back();
        }
    }
    if (packets.size() != 3 || ! packets[2].empty() || packets[1].compare (0, 7, "\x05vorbis") != 0) throw Problem { T8 ("Diesen Dateiaufbau kann Djing nicht ändern") };
    packets.pop_back();
    packets[0] = rewriteComments (packets[0], changes);

    Bytes table, body;
    for (auto& packet : packets)
    {
        for (size_t left = packet.size();; left -= 255) { table += (char) (std::uint8_t) juce::jmin (left, (size_t) 255); if (left < 255) break; }
        body += packet;
    }
    auto out = d.substr (0, pages[0].size);
    std::uint32_t number = 1;
    bool continued = false;
    for (size_t at = 0, s = 0; s < table.size();)
    {
        const auto lacing = table.substr (s, 255);
        size_t length = 0;
        for (char c : lacing) length += (std::uint8_t) c;
        const bool finishes = lacing.find_first_not_of ('\xff') != Bytes::npos;
        // Ohne fertiges Paket auf der Seite ist die Zeitangabe laut Format -1.
        Bytes g = Bytes ("OggS") + '\0' + (char) (continued ? 1 : 0) + Bytes (8, finishes ? '\0' : '\xff') + d.substr (pages[0].at + 14, 4) + putLe (number++) + Bytes (4, '\0') + (char) (std::uint8_t) lacing.size() + lacing + body.substr (at, length);
        g.replace (22, 4, putLe (oggSum (g)));
        out += g;
        at += length;
        s += lacing.size();
        continued = lacing.back() == '\xff';
    }
    for (; page < pages.size(); ++page)
    {
        auto g = d.substr (pages[page].at, pages[page].size);
        g.replace (18, 4, putLe (number++));
        g.replace (22, 4, Bytes (4, '\0'));
        g.replace (22, 4, putLe (oggSum (g)));
        out += g;
    }
    return out;
}

bool load (const juce::File& f, Bytes& data)
{
    juce::FileInputStream in (f);
    if (! in.openedOk() || in.getTotalLength() > 1500ll * 1024 * 1024) return false;
    data.resize ((size_t) in.getTotalLength());
    for (size_t done = 0; done < data.size();)
    {
        const int n = in.read (data.data() + done, (int) juce::jmin (data.size() - done, (size_t) (64 << 20)));
        if (n <= 0) return false;
        done += (size_t) n;
    }
    return true;
}
}

bool handles (const juce::File& f) { return f.hasFileExtension ("mp3;wav;aif;aiff;aifc;ogg"); }

Values read (const juce::File& f)
{
    Values v;
    juce::FileInputStream in (f);
    if (! in.openedOk()) return v;
    char head[12];
    if (in.read (head, 12) != 12) return v;
    const bool wav = std::memcmp (head, "RIFF", 4) == 0;
    if (! wav && std::memcmp (head, "FORM", 4) != 0) return v;
    // Nur die kleinen Blöcke lesen, den Ton überspringen.
    Values info;
    while (! in.isExhausted())
    {
        char id[4];
        if (in.read (id, 4) != 4) break;
        const auto size = (std::int64_t) (std::uint32_t) (wav ? in.readInt() : in.readIntBigEndian());
        const auto next = in.getPosition() + size + (size & 1);
        const Bytes name (id, 4);
        if (size < 32 * 1024 * 1024 && (isId3Chunk (name) || name == "LIST" || name == "NAME" || name == "AUTH"))
        {
            Bytes data ((size_t) size, '\0');
            if (in.read (data.data(), (int) size) != (int) size) break;
            try
            {
                if (isId3Chunk (name)) { if (const auto found = valuesOf (parseId3 (data, 0)); v == Values {}) v = found; }
                else if (name == "NAME") info[title] = fromAny (data).trim();
                else if (name == "AUTH") info[artist] = fromAny (data).trim();
                else if (data.compare (0, 4, "INFO") == 0)
                    for (size_t p = 4; p + 8 <= data.size();)
                    {
                        const size_t n = le (data, p + 4);
                        for (size_t i = 0; i < numFields; ++i)
                            if (data.compare (p, 4, infoIds[i]) == 0) info[i] = fromAny (part (data, p + 8, n)).trim();
                        p += 8 + n + (n & 1);
                    }
            }
            catch (const Problem&) {}
            catch (const std::out_of_range&) {}
        }
        if (! in.setPosition (next)) break;
    }
    for (size_t i = 0; i < numFields; ++i)
        if (v[i].isEmpty()) v[i] = info[i];
    return v;
}

juce::String rewrite (const juce::File& source, const juce::File& target, const Changes& changes)
{
    try
    {
        Bytes data;
        if (! load (source, data)) return T8 ("Datei ist nicht lesbar oder zu groß");
        const auto result = source.hasFileExtension ("mp3") ? rewriteMp3 (data, changes) : source.hasFileExtension ("ogg") ? rewriteOgg (data, changes) : rewriteContainer (data, changes);
        if (! target.replaceWithData (result.data(), result.size()) || target.getSize() != (std::int64_t) result.size())
            return T8 ("Schreiben nicht möglich, ist genug Platz auf dem Laufwerk?");
        return {};
    }
    catch (const Problem& p)          { return p.text; }
    catch (const std::out_of_range&)  { return T8 ("Die Tags in der Datei sind beschädigt"); }
    catch (const std::bad_alloc&)     { return "Zu wenig Arbeitsspeicher"; }
}
}
