#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "DmxOutput.h"
#include "core/Text.h"

namespace dj::light
{
namespace
{
struct Winsock
{
    Winsock()  { WSADATA d; ok = WSAStartup (MAKEWORD (2, 2), &d) == 0; }
    ~Winsock() { if (ok) WSACleanup(); }
    bool ok = false;
};

bool parseAddress (const juce::String& text, in_addr& out) { return InetPtonA (AF_INET, text.toRawUTF8(), &out) == 1; }
juce::String toText (in_addr a)
{
    char buffer[INET_ADDRSTRLEN] {};
    InetNtopA (AF_INET, &a, buffer, sizeof (buffer));
    return buffer;
}
void put16 (std::vector<juce::uint8>& p, size_t at, int v) { p[at] = (juce::uint8) (v >> 8); p[at + 1] = (juce::uint8) v; }
juce::String fieldText (const juce::uint8* p, size_t n)
{
    size_t length = 0;
    while (length < n && p[length] != 0) ++length;
    juce::String s;
    for (size_t i = 0; i < length; ++i) s << juce::String::charToString (p[i] >= 32 && p[i] < 127 ? (juce::juce_wchar) p[i] : (juce::juce_wchar) '?');
    return s.trim();
}
}

std::vector<NetAdapter> NetAdapter::all()
{
    std::vector<NetAdapter> result;
    ULONG size = 32768;
    std::vector<char> buffer;
    ULONG r = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && r == ERROR_BUFFER_OVERFLOW; ++i)
    {
        buffer.resize (size);
        r = GetAdaptersAddresses (AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*> (buffer.data()), &size);
    }
    if (r != NO_ERROR) return result;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*> (buffer.data()); a != nullptr; a = a->Next)
    {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u != nullptr; u = u->Next)
        {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto ip = reinterpret_cast<sockaddr_in*> (u->Address.lpSockaddr)->sin_addr;
            const int prefix = juce::jlimit (0, 32, (int) u->OnLinkPrefixLength);
            auto all = ip;
            all.s_addr |= htonl (prefix == 0 ? 0xffffffffu : prefix == 32 ? 0u : 0xffffffffu >> prefix);
            result.push_back ({ juce::String (a->FriendlyName), toText (ip), toText (all) });
        }
    }
    return result;
}

//==============================================================================
std::vector<juce::uint8> artDmxPacket (int portAddress, juce::uint8 sequence, const Universe& data)
{
    std::vector<juce::uint8> p (18 + data.size());
    std::memcpy (p.data(), "Art-Net", 8);
    p[9] = 0x50;                                // OpDmx, niederwertiges Byte zuerst
    p[11] = 14;                                 // Protokollversion
    p[12] = sequence;
    p[14] = (juce::uint8) portAddress;          // Sub-Net und Universum
    p[15] = (juce::uint8) ((portAddress >> 8) & 0x7f);
    put16 (p, 16, (int) data.size());
    std::copy (data.begin(), data.end(), p.begin() + 18);
    return p;
}

std::vector<juce::uint8> artPollPacket()
{
    std::vector<juce::uint8> p (14);
    std::memcpy (p.data(), "Art-Net", 8);
    p[9] = 0x20;
    p[11] = 14;
    return p;
}

std::vector<juce::uint8> sacnPacket (int universe, juce::uint8 sequence, const juce::Uuid& cid, const Universe& data, bool terminated)
{
    std::vector<juce::uint8> p (638);
    // Root Layer
    put16 (p, 0, 0x0010);
    std::memcpy (p.data() + 4, "ASC-E1.17", 9);
    put16 (p, 16, 0x7000 | (638 - 16));
    p[21] = 0x04;
    std::memcpy (p.data() + 22, cid.getRawData(), 16);
    // Framing Layer
    put16 (p, 38, 0x7000 | (638 - 38));
    p[43] = 0x02;
    std::memcpy (p.data() + 44, "Djing", 5);
    p[108] = 100;                               // Priorität, üblicher Standard
    p[111] = sequence;
    p[112] = terminated ? 0x40 : 0x00;
    put16 (p, 113, universe);
    // DMP Layer
    put16 (p, 115, 0x7000 | (638 - 115));
    p[117] = 0x02;
    p[118] = 0xa1;
    p[122] = 0x01;
    put16 (p, 123, 513);
    std::copy (data.begin(), data.end(), p.begin() + 126);      // 125 ist der Startcode 0
    return p;
}

std::optional<ArtNode> parseArtPollReply (const void* data, size_t size)
{
    const auto* p = static_cast<const juce::uint8*> (data);
    if (size < 194 || std::memcmp (p, "Art-Net", 8) != 0 || p[8] != 0x00 || p[9] != 0x21) return {};
    ArtNode n;
    n.address = juce::String ((int) p[10]) + "." + juce::String ((int) p[11]) + "." + juce::String ((int) p[12]) + "." + juce::String ((int) p[13]);
    n.shortName = fieldText (p + 26, 18);
    n.longName = fieldText (p + 44, 64);
    const int ports = juce::jmin (4, (int) p[173]);
    for (int i = 0; i < ports; ++i)
        if ((p[174 + i] & 0x80) != 0)           // Anschluss gibt Daten aus dem Netz aus
            n.outputs.push_back (((p[18] & 0x7f) << 8) | ((p[19] & 0x0f) << 4) | (p[190 + i] & 0x0f));
    return n;
}

std::vector<ArtNode> findArtNodes (int milliseconds, const std::function<bool()>& cancelled, juce::String& error)
{
    std::vector<ArtNode> found;
    const Winsock winsock;
    const auto s = socket (AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) { error = "Netzwerk nicht verfügbar"; return found; }
    const BOOL yes = TRUE;
    setsockopt (s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*> (&yes), sizeof (yes));
    setsockopt (s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*> (&yes), sizeof (yes));
    const DWORD wait = 100;
    setsockopt (s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*> (&wait), sizeof (wait));
    sockaddr_in local {};
    local.sin_family = AF_INET;
    local.sin_port = htons ((u_short) artnetPort);
    if (bind (s, reinterpret_cast<const sockaddr*> (&local), sizeof (local)) != 0)
    {
        error = T8 ("Der Art-Net-Anschluss 6454 ist durch ein anderes Programm belegt.");
        closesocket (s);
        return found;
    }
    const auto poll = artPollPacket();
    const auto ask = [&]
    {
        for (auto& a : NetAdapter::all())
        {
            sockaddr_in to = local;
            if (parseAddress (a.broadcast, to.sin_addr))
                sendto (s, reinterpret_cast<const char*> (poll.data()), (int) poll.size(), 0, reinterpret_cast<const sockaddr*> (&to), sizeof (to));
        }
    };
    ask();
    bool again = false;
    char buffer[1024];
    for (const auto start = juce::Time::getMillisecondCounter(); juce::Time::getMillisecondCounter() - start < (juce::uint32) milliseconds && ! cancelled();)
    {
        if (! again && juce::Time::getMillisecondCounter() - start > (juce::uint32) milliseconds / 2) { again = true; ask(); }
        sockaddr_in from {};
        int length = sizeof (from);
        const int n = recvfrom (s, buffer, sizeof (buffer), 0, reinterpret_cast<sockaddr*> (&from), &length);
        if (n <= 0) continue;
        auto node = parseArtPollReply (buffer, (size_t) n);
        if (! node) continue;
        node->address = toText (from.sin_addr);     // verlässlicher als die Angabe im Paket
        const auto known = std::find_if (found.begin(), found.end(), [&] (auto& f) { return f.address == node->address; });
        if (known == found.end()) { if (found.size() < 64) found.push_back (*node); }
        else
            for (const int o : node->outputs)       // Nodes mit vielen Ports antworten mehrfach
                if (std::find (known->outputs.begin(), known->outputs.end(), o) == known->outputs.end() && known->outputs.size() < 64) known->outputs.push_back (o);
    }
    closesocket (s);
    return found;
}

//==============================================================================
class DmxOutput::Socket
{
public:
    ~Socket() { close(); }
    bool isOpen() const { return handle != INVALID_SOCKET; }
    void close() { if (isOpen()) closesocket (handle); handle = INVALID_SOCKET; }

    bool open (const OutputConfig& c, juce::String& error)
    {
        close();
        sockaddr_in local {};
        local.sin_family = AF_INET;
        juce::String broadcast ("255.255.255.255");
        if (c.adapter.isNotEmpty())
        {
            bool found = false;
            for (auto& a : NetAdapter::all())
                if (a.name == c.adapter && ! found && parseAddress (a.address, local.sin_addr)) { found = true; broadcast = a.broadcast; }
            if (! found) { error = T8 ("Netzwerkanschluss \"") + c.adapter + T8 ("\" ist nicht verbunden"); return false; }
        }
        multicast = c.sacn && c.target.isEmpty();
        target = {};
        target.sin_family = AF_INET;
        target.sin_port = htons ((u_short) (c.port > 0 ? c.port : c.sacn ? sacnPort : artnetPort));
        if (! multicast && ! parseAddress (c.target.isEmpty() ? broadcast : c.target, target.sin_addr))
        {
            error = T8 ("Ungültige IP-Adresse: ") + c.target;
            return false;
        }
        handle = socket (AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (! isOpen()) { error = T8 ("Netzwerk nicht verfügbar"); return false; }
        const BOOL yes = TRUE;
        setsockopt (handle, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*> (&yes), sizeof (yes));
        if (c.adapter.isNotEmpty())
            setsockopt (handle, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*> (&local.sin_addr), sizeof (local.sin_addr));
        const DWORD ttl = 8;
        setsockopt (handle, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*> (&ttl), sizeof (ttl));
        if (bind (handle, reinterpret_cast<const sockaddr*> (&local), sizeof (local)) != 0)
        {
            error = "Netzwerkfehler " + juce::String (WSAGetLastError());
            close();
            return false;
        }
        return true;
    }

    bool write (int universe, const std::vector<juce::uint8>& p, juce::String& error)
    {
        auto to = target;
        if (multicast) to.sin_addr.s_addr = htonl (0xefff0000u | (juce::uint32) (universe & 0xffff));       // 239.255.x.y
        if (sendto (handle, reinterpret_cast<const char*> (p.data()), (int) p.size(), 0, reinterpret_cast<const sockaddr*> (&to), sizeof (to)) == (int) p.size())
            return true;
        const int code = WSAGetLastError();
        error = code == WSAENETUNREACH || code == WSAEHOSTUNREACH ? T8 ("Ziel nicht erreichbar, bitte Netzwerkkabel und IP-Adresse prüfen") : "Netzwerkfehler " + juce::String (code);
        return false;
    }

private:
    const Winsock winsock;
    SOCKET handle = INVALID_SOCKET;
    sockaddr_in target {};
    bool multicast = false;
};

DmxOutput::DmxOutput (ControlRegistry& r)
    : Thread ("Licht"), enabled (r.get ("light.output")), master (r.get ("light.master")), blackout (r.get ("light.blackout")), strobe (r.get ("light.strobe"))
{
    startThread();
}

DmxOutput::~DmxOutput() { stopThread (3000); }

void DmxOutput::setScene (std::shared_ptr<const LightScene> s)
{
    const std::scoped_lock l (lock);
    scene = std::move (s);
}

DmxOutput::Status DmxOutput::getStatus() const
{
    const std::scoped_lock l (lock);
    return status;
}

std::map<int, Universe> DmxOutput::compute (const LightScene& s, bool dark) const
{
    std::map<int, Universe> result;
    const RenderOptions o { master.get(), dark || blackout.isOn(), strobe.isOn() };
    std::vector<Fixture> mixed;
    const bool moving = ! s.layers.empty() || s.animated;
    if (moving)
    {
        mixed = s.fixtures;
        const double now = juce::Time::getMillisecondCounterHiRes();
        compose (mixed, s.layers, { now, s.tempo != nullptr ? s.tempo->at (now) : BeatNow {} });
    }
    for (auto& f : moving ? mixed : s.fixtures)
        if (f.mode != nullptr) render (f, o, result[f.universe]);     // neue Universen beginnen bei null
    return result;
}

void DmxOutput::send (Socket& socket, const OutputConfig& c, int universe, const Universe& data, bool terminated)
{
    auto& s = sent[universe];
    // Art-Net: 0 hieße "Reihenfolge nicht prüfen"
    if (++s.sequence == 0 && ! c.sacn) s.sequence = 1;
    const int number = c.number (universe);
    if (socket.write (number, c.sacn ? sacnPacket (number, s.sequence, cid, data, terminated) : artDmxPacket (number, s.sequence, data), sendError))
        ++packets;
}

/** Lampen dunkel schalten, ohne Moving Heads zu bewegen; danach meldet sich sACN ordentlich ab. */
void DmxOutput::farewell (Socket& socket)
{
    if (! socket.isOpen()) return;
    auto last = lastScene != nullptr ? compute (*lastScene, true) : std::map<int, Universe>();
    for (auto& [u, s] : sent) last.try_emplace (u);
    for (int i = 0; i < (active.sacn ? 6 : 3); ++i)
    {
        for (auto& [u, data] : last) send (socket, active, u, data, i >= 3);
        juce::Thread::sleep (5);
    }
    sent.clear();
    socket.close();
}

void DmxOutput::run()
{
    Socket socket;
    double nextOpen = 0.0, second = juce::Time::getMillisecondCounterHiRes();
    double next = second;
    while (! threadShouldExit())
    {
        std::shared_ptr<const LightScene> now;
        { const std::scoped_lock l (lock); now = scene; }
        const double time = juce::Time::getMillisecondCounterHiRes();
        const bool wanted = enabled.isOn() && now != nullptr;
        juce::String openError;

        if (socket.isOpen() && (! wanted || ! (now->config == active)))
        {
            farewell (socket);
            nextOpen = 0.0;
        }
        if (wanted && ! socket.isOpen() && time >= nextOpen)
        {
            active = now->config;
            cid = juce::Uuid (active.cid);
            nextOpen = time + 1000.0;           // z. B. Kabel gezogen: jede Sekunde neu versuchen
            sendError.clear();
            if (! socket.open (active, openError))
            {
                const std::scoped_lock l (lock);
                status = { false, 0, 0, openError };
            }
        }
        if (socket.isOpen())
        {
            auto frame = compute (*now, false);
            for (auto& [u, s] : sent) frame.try_emplace (u);       // nicht mehr belegte Universen auf null
            for (auto& [u, data] : frame)
            {
                auto& s = sent[u];
                const bool changed = ! s.valid || s.data != data;
                if (! changed && s.repeats >= 3 && time - s.lastMs < 800.0) continue;
                s.repeats = changed ? 1 : s.repeats + 1;
                s.data = data;
                s.valid = true;
                s.lastMs = time;
                send (socket, active, u, data);
            }
            lastScene = now;
        }
        if (time - second >= 1000.0 || (! wanted && status.sending))
        {
            const std::scoped_lock l (lock);
            if (socket.isOpen()) status = { true, (int) sent.size(), juce::roundToInt (packets * 1000.0 / (time - second)), sendError };
            else if (! wanted)   status = {};
            packets = 0;
            sendError.clear();
            second = time;
        }
        next = juce::jmax (next + 25.0, time);
        wait (juce::jmax (1.0, next - juce::Time::getMillisecondCounterHiRes()));
    }
    farewell (socket);
}
}
