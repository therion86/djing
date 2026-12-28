#include "core/ControlCatalog.h"
#include "light/LightSync.h"
#include "audio/TrackLoader.h"
#include "library/DatabaseManager.h"
#include "library/MusicLibrary.h"
#include "video/NowPlaying.h"
#include "Rig.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <numeric>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>
#include <set>

using namespace dj;
using namespace dj::light;

namespace
{
int parameter (const char* id)
{
    for (int i = 0; i < (int) lightParameters.size(); ++i)
        if (juce::String (lightParameters[(size_t) i].id) == id) return i;
    return -1;
}

Fixture makeFixture (std::shared_ptr<const Mode> mode, int address = 1)
{
    Fixture f;
    f.id = 1;
    f.mode = std::move (mode);
    f.address = address;
    f.reset();
    return f;
}
Fixture fromSlots (std::vector<Slot> slots, int address = 1) { return makeFixture (std::make_shared<Mode> (modeFromSlots ("Test", slots)), address); }

Universe rendered (const Fixture& f, RenderOptions o = {})
{
    Universe u {};
    render (f, o, u);
    return u;
}

const char* const gdtf = R"(<?xml version="1.0" encoding="UTF-8" standalone="no"?>
<GDTF DataVersion="1.2"><FixtureType Name="Spot" LongName="Prüf Spot" Manufacturer="Test" FixtureTypeID="0a1b2c3d-0000-4000-8000-123456789abc">
<Geometries><Geometry Name="Base"><Axis Name="Yoke"><Axis Name="Head"><Beam Name="Lens"/></Axis></Axis>
<GeometryReference Name="P1" Geometry="Pixel"><Break DMXBreak="1" DMXOffset="1"/></GeometryReference>
<GeometryReference Name="P2" Geometry="Pixel"><Break DMXBreak="1" DMXOffset="4"/></GeometryReference></Geometry>
<Beam Name="Pixel"/></Geometries>
<DMXModes><DMXMode Name="Standard" Geometry="Base"><DMXChannels>
<DMXChannel DMXBreak="1" Offset="1,2" Geometry="Yoke" InitialFunction="Yoke_Pan.Pan.Pan 1"><LogicalChannel Attribute="Pan"><ChannelFunction Name="Pan 1" Attribute="Pan" DMXFrom="0/1" Default="128/1" PhysicalFrom="-270" PhysicalTo="270"/></LogicalChannel></DMXChannel>
<DMXChannel DMXBreak="1" Offset="3" Geometry="Head"><LogicalChannel Attribute="Shutter1">
<ChannelFunction Name="Shutter" Attribute="Shutter1" DMXFrom="0/1" Default="0/1"><ChannelSet Name="Closed" DMXFrom="0/1"/><ChannelSet Name="Open" DMXFrom="32/1"/></ChannelFunction>
<ChannelFunction Name="Strobe" Attribute="Shutter1Strobe" DMXFrom="64/1" Default="64/1"/></LogicalChannel></DMXChannel>
<DMXChannel DMXBreak="1" Offset="4,5" Geometry="Head"><LogicalChannel Attribute="Dimmer"><ChannelFunction Name="Dimmer" Attribute="Dimmer" DMXFrom="0/2" Default="0/2"/></LogicalChannel></DMXChannel>
<DMXChannel DMXBreak="1" Offset="6" Geometry="Pixel"><LogicalChannel Attribute="ColorAdd_R"><ChannelFunction Name="R" Attribute="ColorAdd_R" DMXFrom="0/1" Default="255/1"/></LogicalChannel></DMXChannel>
<DMXChannel DMXBreak="1" Offset="" Geometry="Lens"><LogicalChannel Attribute="Zoom"><ChannelFunction Name="Z" Attribute="Zoom" DMXFrom="0/1"/></LogicalChannel></DMXChannel>
</DMXChannels></DMXMode>
<DMXMode Name="Zwei Adressen" Geometry="Base"><DMXChannels><DMXChannel DMXBreak="2" Offset="1" Geometry="Head"><LogicalChannel Attribute="Dimmer"><ChannelFunction Name="D" Attribute="Dimmer" DMXFrom="0/1"/></LogicalChannel></DMXChannel></DMXChannels></DMXMode>
</DMXModes></FixtureType></GDTF>)";

void writeGdtf (const juce::File& f, const juce::String& xml)
{
    juce::ZipFile::Builder b;
    b.addEntry (std::make_unique<juce::MemoryInputStream> (xml.toRawUTF8(), xml.getNumBytesAsUTF8(), true), 5, "description.xml", juce::Time::getCurrentTime());
    f.deleteFile();
    juce::FileOutputStream out (f);
    b.writeToStream (out, nullptr);
}

/** Empfänger auf dem eigenen PC; das Netzwerk bleibt unberührt. */
struct Receiver
{
    Receiver()
    {
        WSADATA d;
        WSAStartup (MAKEWORD (2, 2), &d);
        s = socket (AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in a {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
        bind (s, reinterpret_cast<sockaddr*> (&a), sizeof (a));
        int n = sizeof (a);
        getsockname (s, reinterpret_cast<sockaddr*> (&a), &n);
        port = ntohs (a.sin_port);
        const DWORD wait = 20;
        setsockopt (s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*> (&wait), sizeof (wait));
    }
    ~Receiver() { closesocket (s); WSACleanup(); }
    std::vector<std::vector<juce::uint8>> collect (int ms)
    {
        std::vector<std::vector<juce::uint8>> all;
        for (const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms; juce::Time::getMillisecondCounter() < end;)
        {
            std::vector<juce::uint8> p (1500);
            if (const int n = recv (s, reinterpret_cast<char*> (p.data()), (int) p.size(), 0); n > 0) { p.resize ((size_t) n); all.push_back (std::move (p)); }
        }
        return all;
    }
    SOCKET s;
    int port = 0;
};
}

struct LightTests : juce::UnitTest
{
    LightTests() : UnitTest ("Licht") {}

    void runTest() override
    {
        values();
        gdtfFiles();
        maFiles();
        packets();
        patch();
        show();
        phasers();
        withMusic();
        layoutsAndMacros();
        fadeOnWire();
        network();
    }

    void values()
    {
        const auto dimmer = parameter ("dimmer"), strobe = parameter ("strobe"), red = parameter ("red"), pan = parameter ("pan");

        beginTest ("Dimmer, Master und Blackout");
        auto f = fromSlots ({ { "Dimmer" }, { "ColorAdd_R" } }, 10);
        expect (setParameter (f, dimmer, 1.0) && setParameter (f, red, 1.0));
        expectEquals ((int) rendered (f)[9], 255);
        expectEquals ((int) rendered (f, { 0.5 })[9], 128);
        expectEquals ((int) rendered (f, { 0.5 })[10], 255);       // Farbe bleibt, der Dimmer regelt
        expectEquals ((int) rendered (f, { 1.0, true })[9], 0);
        f.highlight = true;
        expectEquals ((int) rendered (f, { 1.0, true })[9], 0);     // Blackout geht auch vor "Finden"

        beginTest ("Ohne Dimmerkanal werden die Farben gedimmt");
        f = fromSlots ({ { "ColorAdd_R" }, { "ColorAdd_G" }, { "ColorAdd_B" } });
        setParameter (f, red, 1.0);
        expectEquals ((int) rendered (f)[0], 0);
        expect (setParameter (f, dimmer, 0.5));
        expectEquals ((int) rendered (f)[0], 128);
        expectEquals ((int) rendered (f, { 1.0, true })[0], 0);

        beginTest ("16 Bit, auch mit verstreuten Feinkanaelen, und Umkehrung");
        f = fromSlots ({ { "Pan", 128 }, { "Tilt" }, { "PanFine" }, { "TiltFine" } });
        expectEquals ((int) f.mode->channels.size(), 2);
        setParameter (f, pan, 0x1234 / 65535.0);
        expectEquals ((int) rendered (f)[0], 0x12);
        expectEquals ((int) rendered (f)[2], 0x34);
        f.invertPan = true;
        expectEquals ((int) rendered (f)[0], 0xed);
        expectEquals ((int) rendered (f)[2], 0xcb);
        expectEquals ((int) rendered (f, { 1.0, true })[0], 0xed); // Blackout bewegt keine Lampe

        beginTest ("Strobe nur nach Freigabe");
        f = fromSlots ({ { "Dimmer" }, { "Shutter1Strobe", 8 } });
        setParameter (f, strobe, 1.0);
        expectEquals ((int) rendered (f)[1], 8);
        expectEquals ((int) rendered (f, { 1.0, false, true })[1], 255);
        setParameter (f, strobe, 0.0);
        expectEquals ((int) rendered (f, { 1.0, false, true })[1], 8);

        beginTest ("Nebel endet bei Blackout, Kanaele am Ende laufen nicht ueber");
        f = fromSlots ({ { "Fog1" } }, 512);
        setParameter (f, parameter ("fog"), 1.0);
        expectEquals ((int) rendered (f)[511], 255);
        expectEquals ((int) rendered (f, { 1.0, true })[511], 0);
        f.address = 513;
        expect (rendered (f) == Universe {});

        beginTest ("CMY: Rot nimmt Cyan heraus");
        f = fromSlots ({ { "Dimmer" }, { "ColorSub_C" }, { "ColorSub_M" }, { "ColorSub_Y" } });
        expectEquals (*getParameter (f, red), 1.0);
        setParameter (f, red, 0.0);
        expectEquals ((int) rendered (f)[1], 255);
        expect (! supports (f, pan));
    }

    void gdtfFiles()
    {
        beginTest ("GDTF: Kanaele, Aufloesung, Standardwerte, Pixel");
        juce::String error;
        const auto t = parseGdtf (juce::String::fromUTF8 (gdtf), error);
        expect (t != nullptr, error);
        if (t == nullptr) return;
        expectEquals (t->title(), juce::String::fromUTF8 ("Test Prüf Spot"));
        expectEquals ((int) t->modes.size(), 1);        // der Modus mit zwei Startadressen wird gemeldet statt falsch gepatcht
        expectEquals (t->notes.size(), 1);
        const auto& m = *t->modes[0];
        expectEquals ((int) m.channels.size(), 5);      // Pan, Shutter, Dimmer, zwei Pixel; Zoom ist virtuell
        expectEquals (m.footprint, 9);
        auto f = makeFixture (t->modes[0]);
        auto u = rendered (f);
        expectEquals ((int) u[0], 0x80);
        expectEquals ((int) u[1], 0x80);
        expectEquals ((int) u[2], 32);                  // Shutter offen
        expectEquals ((int) u[5], 255);
        expectEquals ((int) u[8], 255);
        setParameter (f, parameter ("strobe"), 0.0001);
        expectEquals ((int) rendered (f, { 1.0, false, true })[2], 64);
        expectEquals ((int) rendered (f)[2], 32);
        setParameter (f, parameter ("dimmer"), 1.0);
        expectEquals ((int) rendered (f)[3], 255);
        expectEquals ((int) rendered (f)[4], 255);

        beginTest ("GDTF: kaputte Dateien");
        expect (parseGdtf ("<GDTF/>", error) == nullptr && error.isNotEmpty());
        expect (parseGdtf ("kein xml", error) == nullptr);
        const auto file = juce::File::createTempFile (".gdtf");
        file.replaceWithText ("kein zip");
        expect (readGdtf (file, error) == nullptr);
        file.deleteFile();
    }

    void maFiles()
    {
        beginTest ("grandMA2: Kanaele, Aufloesung, Shutter, Pixel, Blackout");
        // Nachgebaut nach dem Aufbau echter Exporte: Kopfteil mit Shutter und 16-Bit-Dimmer, zwei RGB-Pixel ohne Dimmerkanal
        const char* const ma = R"(<?xml version="1.0" encoding="utf-8"?>
<MA xmlns="http://schemas.malighting.de/grandma2/xml/MA" major_vers="3"><FixtureType name="Prüfkopf" mode="Std"><manufacturer>Test</manufacturer><Modules>
<Module><ChannelType attribute="PAN" coarse="1" fine="2" default="32768"><ChannelFunction min_dmx_24="0" max_dmx_24="16777215" subattribute="PAN" attribute="PAN"/></ChannelType>
<ChannelType attribute="SHUTTER" coarse="3"><ChannelFunction min_dmx_24="0" max_dmx_24="2097151" physfrom="0" physto="0" subattribute="SHUTTER"><ChannelSet name="closed" from_dmx="0" to_dmx="31"/></ChannelFunction>
<ChannelFunction name="Strobe" min_dmx_24="2097152" max_dmx_24="14680063" subattribute="STROBE"><ChannelSet name="Open pulse" from_dmx="40" to_dmx="41"/></ChannelFunction>
<ChannelFunction min_dmx_24="14680064" max_dmx_24="16777215" subattribute="SHUTTER"><ChannelSet name="open" from_dmx="224" to_dmx="255"/></ChannelFunction></ChannelType>
<ChannelType attribute="DIM" coarse="4" fine="5"><ChannelFunction min_dmx_24="0" max_dmx_24="16777215" subattribute="DIM"/></ChannelType>
<ChannelType attribute="EFFECTWHEEL" coarse="6"><ChannelFunction min_dmx_24="0" max_dmx_24="8388607" subattribute="NOFEATURE"/><ChannelFunction min_dmx_24="8388608" max_dmx_24="16777215" subattribute="PRISMA1"/></ChannelType></Module>
<Module><ChannelType attribute="COLORRGB1" coarse="1" default="255"><ChannelFunction min_dmx_24="0" max_dmx_24="16777215" physfrom="0" physto="1" subattribute="COLORRGB1"/></ChannelType>
<ChannelType attribute="DIM"><ChannelFunction min_dmx_24="0" max_dmx_24="16777215" subattribute="DIM"/></ChannelType></Module></Modules>
<Instances><Instance module_index="0" patch="1"/><Instance module_index="1" patch="7"/><Instance module_index="1" patch="8"/></Instances></FixtureType></MA>)";
        juce::String error;
        const auto xml = juce::String::fromUTF8 (ma);
        const auto t = parseMa (xml, error);
        expect (t != nullptr, error);
        if (t == nullptr) return;
        expectEquals (t->title(), juce::String::fromUTF8 ("Test Prüfkopf (Std)"));
        expectEquals (t->modes[0]->footprint, 8);
        auto f = makeFixture (t->modes[0]);
        auto u = rendered (f);
        expect (u[0] == 0x80 && u[1] == 0 && u[2] == 224 && u[5] == 0);
        expectEquals ((int) u[6], 0);                                       // Pixel: gedimmt über die Farbe
        const int dimmer = parameter ("dimmer"), strobe = parameter ("strobe"), prism = parameter ("prism");
        setParameter (f, dimmer, 1.0);
        u = rendered (f);
        expect (u[3] == 255 && u[4] == 255 && u[6] == 255 && u[7] == 255);
        expect (rendered (f, { 0.5 })[6] == 128 && rendered (f, { 0.5 })[3] == 128);
        u = rendered (f, { 1.0, true });
        expect (u[3] == 0 && u[4] == 0 && u[6] == 0 && u[7] == 0);           // Blackout erreicht alle Teile
        setParameter (f, strobe, 1.0);
        expect (rendered (f)[2] == 224 && rendered (f, { 1.0, false, true })[2] == 223);
        setParameter (f, prism, 0.5);
        expect (rendered (f)[5] > 128);
        setParameter (f, prism, 0.0);
        expectEquals ((int) rendered (f)[5], 0);

        beginTest ("grandMA2: CMY, gepackte Datei, falsche Dateien");
        const auto cmy = parseMa (xml.replace ("physfrom=\"0\" physto=\"1\" subattribute=\"COLORRGB1\"", "physfrom=\"1\" physto=\"0\" subattribute=\"COLORRGB1\""), error);
        expect (cmy != nullptr && cmy->modes[0]->channels[4].functions[0].attribute == "ColorSub_C");
        const auto file = juce::File::createTempFile (".xmlp");
        {
            juce::FileOutputStream out (file);
            juce::GZIPCompressorOutputStream zip (out, 6, juce::GZIPCompressorOutputStream::windowBitsGZIP);
            zip.write ("MA DATA\0\5=\t\3< \0\0\xef\xbb\xbf", 19);
            zip.write (xml.toRawUTF8(), xml.getNumBytesAsUTF8());
        }
        const auto packed = readFixtureFile (file, error);
        expect (packed != nullptr && packed->key == t->key, error);
        file.replaceWithText ("kaputt");
        expect (readFixtureFile (file, error) == nullptr && error.isNotEmpty());
        file.deleteFile();
        expect (parseMa ("<GMA3 DataVersion=\"1.9\"/>", error) == nullptr && error.contains ("GDTF"));
        expect (parseMa ("<MA/>", error) == nullptr);
    }

    void packets()
    {
        beginTest ("Art-Net-Paket");
        Universe data {};
        data[0] = 1;
        data[511] = 2;
        auto p = artDmxPacket (0x1234, 7, data);
        expectEquals ((int) p.size(), 530);
        const juce::uint8 head[] { 'A', 'r', 't', '-', 'N', 'e', 't', 0, 0x00, 0x50, 0, 14, 7, 0, 0x34, 0x12, 0x02, 0x00, 1 };
        expect (std::memcmp (p.data(), head, sizeof (head)) == 0);
        expectEquals ((int) p[529], 2);

        beginTest ("sACN-Paket");
        const juce::Uuid cid;
        p = sacnPacket (300, 9, cid, data, false);
        expectEquals ((int) p.size(), 638);
        const juce::uint8 root[] { 0x00, 0x10, 0x00, 0x00, 'A', 'S', 'C', '-', 'E', '1', '.', '1', '7', 0, 0, 0, 0x72, 0x6e, 0, 0, 0, 4 };
        expect (std::memcmp (p.data(), root, sizeof (root)) == 0);
        expect (std::memcmp (p.data() + 22, cid.getRawData(), 16) == 0);
        const juce::uint8 framing[] { 0x72, 0x58, 0, 0, 0, 2 };
        expect (std::memcmp (p.data() + 38, framing, sizeof (framing)) == 0);
        const juce::uint8 rest[] { 100, 0, 0, 9, 0, 0x01, 0x2c, 0x72, 0x0b, 0x02, 0xa1, 0, 0, 0, 1, 0x02, 0x01, 0, 1 };
        expect (std::memcmp (p.data() + 108, rest, sizeof (rest)) == 0);
        expectEquals ((int) p[637], 2);
        expectEquals ((int) sacnPacket (1, 0, cid, data, true)[112], 0x40);

        beginTest ("Antwort eines Nodes");
        std::vector<juce::uint8> reply (239);
        std::memcpy (reply.data(), "Art-Net", 8);
        reply[9] = 0x21;
        reply[10] = 10; reply[13] = 5;
        std::memcpy (reply.data() + 26, "Node", 4);
        reply[19] = 1; reply[173] = 2; reply[174] = 0x80; reply[175] = 0x40; reply[190] = 3;
        const auto n = parseArtPollReply (reply.data(), reply.size());
        expect (n.has_value() && n->address == "10.0.0.5" && n->shortName == "Node" && n->outputs == std::vector<int> { 0x13 });
        expect (! parseArtPollReply (reply.data(), 100) && ! parseArtPollReply (artPollPacket().data(), 14));
    }

    void patch()
    {
        const auto dir = juce::File::createTempFile ("licht-test");
        ControlRegistry r;
        registerAllControls (r);
        juce::String customKey;
        {
            LightManager m (r, dir);
            beginTest ("Adressen vergeben");
            expect (m.add ("builtin:drgb", juce::String::fromUTF8 ("4 Kanäle"), "PAR", 3, 0, 0).wasOk());
            expectEquals (m.getFixtures()[2].address, 9);
            expect (m.add ("builtin:dimmer", "1 Kanal", "Front", 1, 1, 6).wasOk());
            expect (m.getProblem (m.getFixtures()[3]).isNotEmpty());        // Überschneidung: erlaubt, aber gemeldet
            expect (m.changeSelected ("builtin:dimmer", "1 Kanal", {}, 1, 512).wasOk());
            expect (m.getProblem (m.getFixtures()[3]).isEmpty());
            expect (m.changeSelected ("builtin:rgb", juce::String::fromUTF8 ("3 Kanäle"), {}, 0, 0).failed());
            expect (m.add ("builtin:rgb", juce::String::fromUTF8 ("3 Kanäle"), {}, 1, 1, 511).failed());
            expect (m.add ("builtin:rgb", juce::String::fromUTF8 ("3 Kanäle"), "Viele", 200, 0, 0).wasOk());
            expectEquals (m.getFixtures().back().universe, 2);
            for (auto& f : m.getFixtures()) expect (m.getProblem (f).isEmpty() && f.lastAddress() <= 512);
            m.removeSelected();
            expectEquals ((int) m.getFixtures().size(), 4);

            beginTest ("Bedienung ueber die Registry");
            r.get ("light.next").set (1.0);
            r.get ("light.next").set (0.0);                                  // kurzer Druck innerhalb eines Bildes
            r.dispatchChanges();
            expect (m.getSelection() == std::vector<int> { m.getFixtures()[0].id });
            r.get ("light.sel.red").set (1.0);
            r.dispatchChanges();
            expectEquals ((int) m.getFixtures()[0].values[1], 255);
            expectEquals ((int) m.getFixtures()[1].values[1], 0);
            r.get ("light.next").set (1.0);
            r.dispatchChanges();
            r.dispatchChanges();
            expectEquals (r.get ("light.sel.red").get(), 0.0);              // Regler zeigen die neue Lampe ...
            expectEquals ((int) m.getFixtures()[0].values[1], 255);         // ... ohne etwas zu verändern
            m.select ({ m.getFixtures()[0].id, m.getFixtures()[1].id });
            r.dispatchChanges();
            expectEquals ((int) m.getFixtures()[1].values[1], 0);

            beginTest ("Eigene Lampe und GDTF-Import");
            expect (m.saveCustom (customKey, "Eigenbau", "Spot", {}, { { "Dimmer" }, { "Pan" }, { "PanFine" } }).wasOk());
            expect (m.add (customKey, juce::String::fromUTF8 ("3 Kanäle"), "Eigene", 1, 0, 0).wasOk());
            expect (m.removeType (customKey).failed());                     // wird benutzt
            const auto file = dir.getChildFile ("quelle.gdtf");
            writeGdtf (file, juce::String::fromUTF8 (gdtf));
            juce::String key;
            expect (m.importFixture (file, key).wasOk() && m.importFixture (file, key).wasOk());
            expectEquals (dir.getChildFile ("lampen").getNumberOfChildFiles (juce::File::findFiles, "*.gdtf"), 1);
            expect (m.add (key, "Standard", "Kopf", 1, 3, 100).wasOk());
            m.setInverted (true, true);
            auto c = m.getConfig();
            c.target = "10.0.0.300";
            expect (m.setConfig (c).failed());
            c.target = "10.0.0.30";
            c.sacn = true;
            expect (m.setConfig (c).wasOk());
        }
        beginTest ("Patch uebersteht Neustart, beschaedigte Datei und fehlenden Lampentyp");
        {
            LightManager m (r, dir);
            expectEquals ((int) m.getFixtures().size(), 6);
            const auto& f = m.getFixtures()[5];
            expect (f.mode != nullptr && f.name == "Kopf" && f.universe == 3 && f.address == 100 && f.invertPan);
            expect (m.getConfig().sacn && m.getConfig().target == "10.0.0.30" && m.getLoadWarning().isEmpty());
        }
        dir.getChildFile ("licht.json").replaceWithText ("{ kaputt");
        dir.getChildFile ("lampen").getChildFile (customKey.fromFirstOccurrenceOf (":", false, false) + ".json").deleteFile();
        {
            LightManager m (r, dir);
            expect (m.getLoadWarning().isNotEmpty() && m.getFixtures().size() == 6);
            expect (m.getFixtures()[4].mode == nullptr && m.getProblem (m.getFixtures()[4]).isNotEmpty());
        }
        dir.deleteRecursively();
    }

    void show()
    {
        const auto dir = juce::File::createTempFile ("licht-show");
        ControlRegistry r;
        registerAllControls (r);
        double now = 1000.0;
        const auto press = [&r] (const juce::String& id) { r.get (id).set (1.0); r.dispatchChanges(); r.get (id).set (0.0); r.dispatchChanges(); r.dispatchChanges(); };
        const auto set = [&r] (const juce::String& id, double v) { r.get (id).set (v); r.dispatchChanges(); r.dispatchChanges(); };
        const int pan = parameter ("pan");
        juce::String headKey;
        {
            LightManager m (r, dir);
            m.clock = [&now] { return now; };
            juce::String hint;
            m.onMessage = [&hint] (const juce::String& t) { hint = t; };
            const auto at = [&] (double ms) { now = ms; m.advance(); r.dispatchChanges(); };
            const auto store = [&] (const juce::String& id) { r.get ("light.store").set (1.0); press (id); };
            const auto raw = [&m] (int lamp, int channel) { return (int) m.getFixtures()[(size_t) lamp].values[(size_t) channel]; };
            expect (m.add ("builtin:drgb", juce::String::fromUTF8 ("4 Kanäle"), "PAR", 3, 0, 0).wasOk());                    // 0-2: Dimmer, R, G, B
            expect (m.add ("builtin:rgb", juce::String::fromUTF8 ("3 Kanäle"), "Leiste", 1, 0, 0).wasOk());                  // 3: ohne Dimmer
            expect (m.saveCustom (headKey, "Test", "Kopf", {}, { { "Dimmer" }, { "Pan", 128 }, { "PanFine" }, { "Tilt", 128 }, { "Gobo1" } }).wasOk());
            expect (m.add (headKey, juce::String::fromUTF8 ("5 Kanäle"), "Kopf", 1, 0, 0).wasOk());                          // 4
            std::vector<int> id;
            for (auto& f : m.getFixtures()) id.push_back (f.id);

            beginTest ("Gruppen und Presets speichern und abrufen");
            m.select ({ id[2], id[0] });
            store ("light.group.1");
            expect (! r.get ("light.store").isOn() && m.getGroup (0).ids == std::vector<int> { id[2], id[0] });
            m.select ({ id[1] });
            store ("light.group.1");                                        // belegt und niemand da, der gefragt werden kann
            expect (m.getGroup (0).ids.size() == 2 && hint.isNotEmpty());
            store ("light.preset.1");
            expect (m.getPreset (0).isEmpty());                             // nichts eingestellt
            press ("light.group.1");
            expect (m.getSelection() == std::vector<int> { id[2], id[0] });
            set ("light.sel.dimmer", 1.0);
            set ("light.sel.red", 1.0);
            set ("light.store.kind", 2.0);
            store ("light.preset.1");
            expect (categoryOf (m.getPreset (0).look) == Category::colour && m.getPreset (0).look.at (id[0]).size() == 3);
            expect (m.getColour (m.getPreset (0)) == juce::Colour (0xffff0000));
            press ("light.clear");
            expect (m.countTouched() == 0 && raw (0, 1) == 0);
            m.select ({ id[0], id[1], id[3], id[4] });
            press ("light.preset.1");
            expect (raw (0, 1) == 255 && raw (1, 1) == 255 && raw (3, 0) == 255 && raw (0, 0) == 0);        // auch andere Lampen und Bauarten
            expect (! m.getFixtures()[4].isTouched());                      // der Kopf hat keine Farbe

            beginTest ("Cue mit Ueberblendung, Handwerte gehen vor");
            press ("light.clear");
            m.select ({ id[0], id[2] });
            press ("light.preset.1");
            set ("light.sel.dimmer", 1.0);
            store ("light.exec.1.go");
            expectEquals ((int) m.getExecutor (0).cues.size(), 1);
            expect (m.editCue (0, 0, "Rot", 2.0, -1.0).wasOk());
            expectEquals (m.getExecutor (0).cues[0].look.at (id[0]).at ("ColorAdd_R").preset, 1);
            press ("light.clear");
            press ("light.exec.1.go");
            expect (m.isRunning (0) && raw (0, 0) == 0);
            at (2000.0);
            expectEquals (raw (0, 0), 128);
            expectEquals (raw (0, 1), 128);
            expect (r.get ("light.sel.dimmer").get() > 0.45);   // Regler zeigen, was die Lampe tut
            at (3000.0);
            expect (raw (0, 0) == 255 && raw (1, 0) == 0);
            set ("light.exec.1.fader", 0.5);
            expect (raw (0, 0) == 128 && raw (0, 1) == 255);                // der Fader dimmt nur
            m.select ({ id[0] });
            set ("light.sel.dimmer", 0.2);
            expect (raw (0, 0) == 51 && raw (2, 0) == 128);
            press ("light.reset");
            expectEquals (raw (0, 0), 128);
            set ("light.exec.1.fader", 1.0);

            beginTest ("Geaendertes Preset aendert Cues und laufendes Licht");
            m.select ({ id[0], id[2] });
            set ("light.sel.red", 0.0);
            set ("light.sel.blue", 1.0);
            expect (m.storePreset (0, Category::colour, false).failed() && m.storePreset (0, Category::colour, true).wasOk());
            press ("light.clear");
            expect (raw (0, 1) == 0 && raw (0, 3) == 255 && raw (0, 0) == 255);

            beginTest ("Zweiter Cue baut auf dem ersten auf, danach Aus");
            m.select ({ id[0] });
            set ("light.sel.dimmer", 0.0);
            set ("light.sel.dimmer", 0.4);
            store ("light.exec.1.go");
            expect (m.editCue (0, 1, {}, 0.0, -1.0).wasOk());
            press ("light.clear");
            press ("light.exec.1.go");
            expect (raw (0, 0) == 102 && raw (0, 3) == 255 && raw (2, 0) == 255);
            press ("light.exec.1.back");
            at (now + 2000.0);
            expect (raw (0, 0) == 255 && m.getExecutor (0).current == 0);
            press ("light.exec.1.off");                                     // 1 s
            at (now + 500.0);
            expect (raw (0, 0) == 128 && raw (0, 3) == 255);                // Farbe hält, bis es dunkel ist
            at (now + 600.0);
            expect (raw (0, 0) == 0 && raw (0, 3) == 0 && ! m.isRunning (0));

            beginTest ("Zwei Executoren: hellster Dimmer, letzte Farbe; Flash");
            m.select ({ id[0] });
            set ("light.sel.dimmer", 0.5);
            set ("light.sel.green", 1.0);
            store ("light.exec.2.go");
            m.editCue (1, 0, {}, 0.0, -1.0);
            m.editCue (0, 0, {}, 0.0, -1.0);
            press ("light.clear");
            press ("light.exec.1.go");
            press ("light.exec.2.go");
            expect (raw (0, 0) == 255 && raw (0, 2) == 255 && raw (0, 3) == 0);
            press ("light.exec.1.off");
            at (now + 1100.0);
            expect (raw (0, 0) == 128 && raw (0, 2) == 255);
            press ("light.exec.2.off");
            at (now + 1100.0);
            set ("light.exec.1.fader", 0.0);
            r.get ("light.exec.1.flash").set (1.0);
            r.dispatchChanges();
            expect (raw (0, 0) == 255 && m.isRunning (0));
            r.get ("light.exec.1.flash").set (0.0);
            r.dispatchChanges();
            expect (raw (0, 0) == 0 && ! m.isRunning (0));
            set ("light.exec.1.fader", 1.0);

            beginTest ("Bewegung blendet, Gobo springt, Folge laeuft von selbst");
            m.select ({ id[4] });
            set ("light.sel.dimmer", 1.0);
            set ("light.sel.pan", 0.0);
            set ("light.sel.gobo", 0.2);
            store ("light.exec.3.go");
            set ("light.sel.pan", 1.0);
            set ("light.sel.gobo", 0.8);
            store ("light.exec.3.go");
            expect (m.editCue (2, 0, "Links", 0.0, 0.0).wasOk());
            expect (m.getExecutor (2).cues[0].follow >= 0.2);               // schneller waere ein Stroboskop
            m.editCue (2, 0, "Links", 0.0, 1.0);
            m.editCue (2, 1, "Rechts", 1.0, 1.0);
            press ("light.clear");
            press ("light.exec.3.go");
            expect (raw (4, 1) == 0 && raw (4, 3) == 51);
            const double start = now;
            at (start + 1000.0);
            expectEquals (m.getExecutor (2).current, 1);
            at (start + 1500.0);
            expect (std::abs (*getParameter (m.getFixtures()[4], pan) - 0.5) < 0.01 && raw (4, 3) == 204);
            at (start + 1950.0);
            at (start + 2010.0);
            expect (juce::exactlyEqual (*getParameter (m.getFixtures()[4], pan), 1.0));      // Endstand auch, während die Folge wartet
            at (start + 3000.0);                                            // 1 s Fade und 1 s Pause: wieder von vorn
            expectEquals (m.getExecutor (2).current, 0);
            press ("light.exec.3.off");
            at (now + 1100.0);

            beginTest ("Cues ordnen, laden, loeschen");
            m.moveCue (0, 0, 1);
            expect (m.getExecutor (0).cues[1].name == "Rot");
            m.moveCue (0, 1, -1);
            m.loadCue (0, 1);
            expect (m.countTouched() == 2 && raw (0, 0) == 102 && raw (2, 0) == 255);
            press ("light.clear");
            m.renameGroup (0, "Vorn");
            m.editExecutor (2, "Kopf", 3.0, false);

            beginTest ("Neuer Lampenmodus behaelt Cues, entfernte Lampen verschwinden");
            auto slots = m.findType (headKey)->slots;
            slots.insert (slots.begin(), Slot { "Shutter1Strobe", 8 });
            expect (m.saveCustom (headKey, "Test", "Kopf", {}, slots).wasOk());
            press ("light.exec.3.go");
            expect (raw (4, 0) == 8 && raw (4, 1) == 255 && raw (4, 2) == 0);
            m.select ({ id[2] });
            m.removeSelected();
            expect (m.getGroup (0).ids == std::vector<int> { id[0] } && ! m.getExecutor (0).cues[0].look.contains (id[2]));
            expect (raw (3, 0) == 8 && raw (3, 1) == 255);                  // laufender Executor folgt dem neuen Patch
        }
        beginTest ("Show uebersteht den Neustart, nichts laeuft von selbst los");
        {
            LightManager m (r, dir);
            expect (m.getGroup (0).name == "Vorn" && ! m.getPreset (0).isEmpty() && m.getPreset (1).isEmpty());
            const auto& e = m.getExecutor (2);
            expect (e.name == "Kopf" && ! e.loop && e.cues.size() == 2 && juce::exactlyEqual (e.offFade, 3.0));
            if (e.cues.size() == 2) expect (e.cues[1].name == "Rechts" && juce::exactlyEqual (e.cues[1].fade, 1.0) && juce::exactlyEqual (e.cues[1].follow, 1.0));
            expect (m.getExecutor (0).cues.size() == 2 && m.getExecutor (0).cues[0].look.begin()->second.at ("ColorAdd_B").preset == 1 && m.getExecutor (0).cues[1].follow < 0.0);
            for (int i = 0; i < numLightExecutors; ++i) expect (! m.isRunning (i));
            m.clearPreset (0);
            expect (m.getExecutor (0).cues[0].look.begin()->second.at ("ColorAdd_B").preset == 0 && m.getExecutor (0).cues[0].look.begin()->second.at ("ColorAdd_B").value > 0.99);
            m.removeCue (0, 0);
            m.removeCue (0, 0);
            expect (m.getExecutor (0).cues.empty());
        }
        dir.deleteRecursively();
    }

    void phasers()
    {
        const auto near_ = [this] (double a, double b, double tolerance = 0.01) { expect (std::abs (a - b) <= tolerance, juce::String (a, 4) + " statt " + juce::String (b, 4)); };
        const auto single = [] (Phaser p, int index, int count, double beats, bool strobe = true, double bpm = 120.0)
        {
            p.tidy();
            const auto f = fromSlots ({ { "Dimmer" } });
            const auto w = makeWave (f, 0, p, { 1, index, count });
            return w->at ({ beats, bpm, strobe });
        };
        beginTest ("Phaser: Schritte, Uebergang, Breite, Kurven");
        Phaser p;
        p.beats = 4.0;
        p.spread = 0.0;
        p.curve = Curve::linear;
        p.steps = { { { { 0, 1.0 } }, 1.0, 0.0 }, { { { 0, 0.0 } }, 3.0, 0.5 } };
        near_ (single (p, 0, 1, 0.5), 1.0);
        near_ (single (p, 0, 1, 1.75), 0.5);            // Mitte des Übergangs: 1,5 von 3 Schlägen
        near_ (single (p, 0, 1, 3.0), 0.0);
        near_ (single (p, 0, 1, 4.5), 1.0);             // zweiter Umlauf
        p.steps = { { { { 0, 1.0 } } }, { { { 0, 0.0 } } } };
        p.curve = Curve::soft;
        near_ (single (p, 0, 1, 0.5), 0.1464);

        beginTest ("Phaser: Verteilung, Gruppen, Bloecke, Wings, Richtung");
        const auto offsets = [] (const Phaser& q, int count) { std::vector<double> r; for (int i = 0; i < count; ++i) r.push_back (phaserOffset (q, i, count)); return r; };
        p.spread = 1.0;
        expect (offsets (p, 4) == std::vector<double> { 0.0, 0.25, 0.5, 0.75 });
        p.blocks = 2;
        expect (offsets (p, 4) == std::vector<double> { 0.0, 0.0, 0.5, 0.5 });
        p.blocks = 1; p.wings = 2;
        expect (offsets (p, 4) == std::vector<double> { 0.0, 0.5, 0.5, 0.0 });
        expect (offsets (p, 5) == std::vector<double> { 0.0, 1.0 / 3.0, 2.0 / 3.0, 1.0 / 3.0, 0.0 });      // ungerade Anzahl
        p.wings = 1; p.groups = 2;
        expect (offsets (p, 4) == std::vector<double> { 0.0, 0.5, 0.0, 0.5 });
        p.groups = 0; p.direction = Direction::random;
        const auto scattered = offsets (p, 16);
        expect (std::set<double> (scattered.begin(), scattered.end()).size() == 16 && scattered == offsets (p, 16));

        beginTest ("Lauflicht: immer genau eine Lampe, egal wie viele");
        for (const int count : { 2, 3, 8, 13 })
            for (const int which : { 0, 1 })                            // vorwärts, hin und her
                for (double b = 0.013; b < 8.0; b += 0.05)
                {
                    int lit = 0;
                    for (int i = 0; i < count; ++i) lit += single (phaserTemplates()[(size_t) which], i, count, b) > 0.5;
                    if (lit != 1) { expect (false, juce::String (lit) + " von " + juce::String (count) + " an bei " + juce::String (b)); break; }
                }
        expect (single (phaserTemplates()[0], 0, 8, 0.1) > 0.5 && single (phaserTemplates()[0], 1, 8, 0.6) > 0.5);      // Reihenfolge der Auswahl

        beginTest ("Hoechstens drei Blitze je Sekunde ohne Strobe-Freigabe");
        p = {};
        p.beats = 0.25; p.spread = 0.0;
        p.steps = { { { { 0, 1.0 } }, 1.0, 0.0 }, { { { 0, 0.0 } }, 1.0, 0.0 } };
        const auto flashes = [&] (bool strobe)
        {
            int n = 0;
            double last = 0.0;
            for (double s = 0.0; s < 10.0; s += 0.005) { const double v = single (p, 0, 1, s * 174.0 / 60.0, strobe, 174.0); n += v > 0.5 && last < 0.5; last = v; }
            return n;
        };
        expect (flashes (false) <= 30 && flashes (false) >= 10 && flashes (true) > 100, juce::String (flashes (false)) + " / " + juce::String (flashes (true)));
        for (auto& t : phaserTemplates())
        {
            auto copy = phaserFromVar (juce::JSON::parse (juce::JSON::toString (phaserToVar (t))));
            expect (copy.name == t.name && copy.steps.size() == t.steps.size() && copy.direction == t.direction && copy.solo == t.solo && copy.groups == t.groups && copy.parameters() == t.parameters(), t.name);
        }

        beginTest ("Phaser nach Sound: leise = erster, laut = letzter Schritt");
        {
            const auto lit = [] (Phaser q, int index, int count, double level, bool strobe = true)
            {
                q.tidy();
                const auto w = makeWave (fromSlots ({ { "Dimmer" } }), 0, q, { 1, index, count });
                BeatNow b { 0.3, 120.0, strobe };
                b.sound[(size_t) q.drive - 1] = level;
                return w->at (b);
            };
            const auto& pulse = phaserTemplates()[firstSoundPhaser];
            const auto& meter = phaserTemplates()[firstSoundPhaser + 1];
            expect (pulse.drive == Drive::bass && meter.drive == Drive::total);
            near_ (lit (pulse, 0, 1, 0.0), 0.05);
            near_ (lit (pulse, 3, 8, 1.0), 1.0);
            near_ (lit (meter, 0, 8, 0.5), 1.0);
            near_ (lit (meter, 7, 8, 0.5), 0.0);
            near_ (lit (meter, 7, 8, 1.0), 1.0);
            auto mirrored = meter;
            mirrored.direction = Direction::backward;
            near_ (lit (mirrored, 7, 8, 0.5), 1.0);
            near_ (lit (mirrored, 0, 8, 0.5), 0.0);
            Phaser many = pulse;                                            // an, aus, an, aus, an
            many.steps = { { { { 0, 0.0 } } }, { { { 0, 1.0 } } }, { { { 0, 0.0 } } }, { { { 0, 1.0 } } } };
            near_ (lit (many, 0, 1, 1.0 / 3.0), 1.0);
            near_ (lit (many, 0, 1, 1.0 / 3.0, false), 1.0 / 3.0);          // ohne Freigabe nur ein Anstieg
            expect (phaserFromVar (phaserToVar (meter)) == meter && phaserFromVar (phaserToVar (phaserTemplates()[0])).drive == Drive::beat);
        }
        beginTest ("Lautstaerken: Bassdrum, leise Songs, Break, Blitzgrenze, Stillstand");
        for (const double rate : { 44100.0, 48000.0, 96000.0 })
        {
            ControlRegistry controls;
            registerAllControls (controls);
            SoundLevels levels (controls);
            levels.prepare (rate);
            struct Count { int rises = 0, fast = 0; double low = 1.0, high = 0.0, highs = 0.0; };
            double t = 0.0, value = 0.0;
            bool up = false;
            double lastRise = -10.0;
            const auto play = [&] (double seconds, double bpm, double gain, bool free)      // Kick mit 55 Hz
            {
                Count c;
                for (const double end = t + seconds; t < end;)
                {
                    std::array<float, 64> x;
                    for (auto& s : x)
                    {
                        const double since = std::fmod (t, 60.0 / bpm);
                        s = (float) (gain * std::exp (-since * 18.0) * std::sin (since * 55.0 * juce::MathConstants<double>::twoPi));
                        t += 1.0 / rate;
                    }
                    levels.process (x.data(), x.data(), (int) x.size());
                    const auto l = levels.read (free);
                    if (l[0] > value + 1.0e-6) { if (! up) { ++c.rises; c.fast += t - lastRise < 0.33; lastRise = t; } up = true; }
                    else if (l[0] < value - 1.0e-6) up = false;
                    value = l[0];
                    c.low = juce::jmin (c.low, l[0]); c.high = juce::jmax (c.high, l[0]); c.highs = juce::jmax (c.highs, l[2]);
                }
                return c;
            };
            play (2.0, 125.0, 0.8, false);
            auto c = play (8.0, 125.0, 0.8, false);
            expect (std::abs (c.rises - 17) <= 1 && c.high > 0.9 && c.low < 0.35, juce::String (c.rises) + " Anstiege, " + juce::String (c.low, 2) + " bis " + juce::String (c.high, 2));
            expect (c.highs < 0.4, "Hoehen bei reinem Bass: " + juce::String (c.highs, 2));
            play (30.0, 125.0, 0.1, false);                                 // leiser Song: passt sich an
            c = play (4.0, 125.0, 0.1, false);
            expect (c.high > 0.9 && c.low < 0.35, "leise: " + juce::String (c.low, 2) + " bis " + juce::String (c.high, 2));
            play (2.0, 480.0, 0.8, false);
            c = play (10.0, 480.0, 0.8, false);                             // acht Schläge je Sekunde
            expect (c.rises <= 30 && c.fast == 0, juce::String (c.rises) + " Anstiege, davon zu schnell " + juce::String (c.fast));
            // Kick über einem durchgehenden Basston, wie bei Synthesizer-Musik: Jeder Schlag zählt, der Ton allein nicht.
            {
                SoundLevels song (controls);
                song.prepare (rate);
                int hits = 0; double before = 0.0, lowest = 1.0, padLow = 1.0, padHigh = 0.0;
                bool rising = false;
                for (int i = 0; i < (int) (rate * 24.0); ++i)
                {
                    const double time = i / rate, since = std::fmod (time, 0.625), turn = juce::MathConstants<double>::twoPi;
                    const bool drums = time < 14.0;
                    const float s = (float) (drums ? 0.25 * std::sin (time * 80.0 * turn) + 0.45 * std::exp (-since * 20.0) * std::sin (since * 55.0 * turn)
                                                   : (0.15 + 0.1 * std::sin (time * 0.4 * turn)) * std::sin (time * 700.0 * turn));
                    song.process (&s, &s, 1);
                    if (i % 480 != 0) continue;
                    const double v = song.read (false)[0];
                    if (time > 4.0 && time < 14.0)
                    {
                        if (v > before + 0.2 && ! rising) { ++hits; rising = true; }
                        if (v < before) rising = false;
                        lowest = juce::jmin (lowest, v);
                    }
                    if (time > 18.0) { padLow = juce::jmin (padLow, v); padHigh = juce::jmax (padHigh, v); }
                    before = v;
                }
                expect (std::abs (hits - 16) <= 1 && lowest < 0.3, juce::String (hits) + " Schlaege, tiefster Wert " + juce::String (lowest, 2));
                expect (padHigh > 0.3 && padLow < padHigh - 0.1, "ohne Schlagzeug: " + juce::String (padLow, 2) + " bis " + juce::String (padHigh, 2));
            }
            play (3.0, 125.0, 0.0, false);
            c = play (2.0, 125.0, 0.0, false);
            expect (c.high < 0.01, "Stille: " + juce::String (c.high, 3));
            play (1.0, 125.0, 0.8, true);
            juce::Thread::sleep (350);
            expect (juce::exactlyEqual (levels.read (true)[0], 0.0), "Audio steht, Licht bleibt an");
        }

        beginTest ("Verlauf: Zwischenpunkt, Ziehen, Entfernen");
        {
            Phaser base;
            base.curve = Curve::linear;
            base.steps = { { { { 0, 1.0 } }, 1.0, 1.0 }, { { { 0, 0.0 } }, 1.0, 1.0 } };
            const auto before = previewWave (base, 0);
            near_ (before.at ({ 0.25 }), 0.5);
            const auto same = [&] (const Phaser& q, const char* what)
            {
                const auto after = previewWave (q, 0);
                double worst = 0.0;
                for (double t = 0.0; t < 1.0; t += 0.01) worst = juce::jmax (worst, std::abs (after.at ({ t }) - before.at ({ t })));
                expect (worst < 1.0e-6, juce::String (what) + ": Abweichung " + juce::String (worst, 6));
            };
            auto q = base;
            expectEquals (insertStep (q, 0.3), 0);
            expect (q.steps.size() == 3);
            same (q, "Zwischenpunkt allein aendert den Verlauf nicht");
            expectEquals (insertStep (q, 0.301), 1);             // sehr schmaler Schritt
            auto tidied = q;
            tidied.tidy();
            expect (tidied == q, "schmale Schritte ueberstehen die Grenzen");
            same (q, "zweiter Punkt");
            light::removeStep (q, 1);
            light::removeStep (q, 0);
            same (q, "Entfernen");
            moveStepEnd (q, 0, 0.75);
            near_ (previewWave (q, 0).widths[0], 0.75);
            moveStepEnd (q, 0, 5.0);
            expect (previewWave (q, 0).widths[1] > 0.004, "Nachbar verschwindet nicht");
            auto last = q;
            moveStepEnd (last, 1, 0.2);
            expect (last == q, "der letzte Punkt bleibt am Ende");
            light::removeStep (q, 1); light::removeStep (q, 0);
            expect (q.steps.size() == 1, "ein Schritt bleibt");
            // Harte Spruenge bleiben hart
            q = base;
            for (auto& s : q.steps) s.transition = 0.0;
            insertStep (q, 0.2);
            expect (q.steps[0].transition <= 0.0 && q.steps[1].transition <= 0.0 && q.steps[0].values[0] == 1.0);
            // Nach Sound: zwischen leise und laut
            q = base;
            q.drive = Drive::bass;
            expectEquals (insertStep (q, 0.5), 1);
            near_ (q.steps[1].values[0], 0.5);
            while (q.steps.size() < 32) insertStep (q, 0.5);
            expectEquals (insertStep (q, 0.5), -1);
        }

        beginTest ("Takt: folgt dem Deck, Takteins bleibt Takteins, laeuft frei weiter");
        ControlRegistry r;
        registerAllControls (r);
        Tempo tempo (r);
        double deck = 100.0;
        for (double ms = 0.0; ms <= 4000.0; ms += 25.0) { deck = 100.0 + ms * 128.0 / 60000.0; tempo.follow (ms, 128.0, &deck); }
        near_ (std::remainder (tempo.at (4000.0).beats - deck, 4.0), 0.0);
        deck += 2.0;
        tempo.follow (4025.0, 128.0, &deck);
        near_ (std::remainder (tempo.at (4025.0).beats - deck, 4.0), 0.0);
        const double before = tempo.at (4025.0).beats;
        near_ (tempo.at (34025.0).beats - before, 64.0);
        r.get ("light.speed").set (3.0);
        near_ (tempo.at (4025.0).bpm, 256.0);
        r.get ("light.speed").set (2.0);

        const auto dir = juce::File::createTempFile ("licht-phaser");
        double now = 0.0;
        const auto press = [&r] (const juce::String& id) { r.get (id).set (1.0); r.dispatchChanges(); r.get (id).set (0.0); r.dispatchChanges(); r.dispatchChanges(); };
        const auto set = [&r] (const juce::String& id, double v) { r.get (id).set (v); r.dispatchChanges(); r.dispatchChanges(); };
        juce::String key;
        std::vector<int> id;
        {
            LightManager m (r, dir);
            m.clock = [&now] { return now; };
            juce::String hint;
            m.onMessage = [&hint] (const juce::String& t) { hint = t; };
            const auto at = [&] (double beats) { now = beats * 500.0; m.advance(); r.dispatchChanges(); };                  // 120 BPM
            const auto store = [&] (const juce::String& what) { r.get ("light.store").set (1.0); press (what); };
            const auto raw = [&m] (int lamp, int channel) { return (int) m.getFixtures()[(size_t) lamp].values[(size_t) channel]; };
            m.getTempo().follow (0.0, 120.0, nullptr);
            expect (m.add ("builtin:drgbw", juce::String::fromUTF8 ("5 Kanäle"), "PAR", 4, 0, 0).wasOk());
            expect (m.saveCustom (key, "Test", "Kopf", {}, { { "Dimmer" }, { "Pan", 128 }, { "PanFine" }, { "Tilt", 128 }, { "TiltFine" } }).wasOk());
            expect (m.add (key, juce::String::fromUTF8 ("5 Kanäle"), "Kopf", 2, 0, 0).wasOk());
            for (auto& f : m.getFixtures()) id.push_back (f.id);

            beginTest ("Vorgabe an und aus, in der Reihenfolge der Auswahl");
            m.select ({});
            press ("light.phaser.1");
            expect (hint.isNotEmpty() && m.countTouched() == 0);
            m.select ({ id[3], id[2], id[1], id[0] });
            press ("light.phaser.1");
            expect (m.isPhaserOn (0));
            at (0.5);
            expect (raw (3, 0) == 255 && raw (2, 0) == 0 && raw (0, 0) == 0);
            at (1.5);
            expect (raw (3, 0) == 0 && raw (2, 0) == 255);
            press ("light.phaser.1");
            expect (! m.isPhaserOn (0) && m.countTouched() == 0 && raw (2, 0) == 0);

            beginTest ("Farbphaser schaltet Weiss ab, Farbe von Hand haelt ihn an");
            set ("light.sel.white", 1.0);
            hint.clear();
            press ("light.phaser.11");                                      // Farben im Takt, 16 Schläge
            expect (raw (0, 4) == 0 && hint.contains ("Dimmer"));
            at (5.0);
            expect (raw (0, 1) == 0 && raw (0, 3) == 255);
            set ("light.sel.green", 0.5);
            at (9.0);
            expect (raw (0, 1) == 0 && raw (0, 2) == 128 && raw (0, 3) == 255 && ! m.isPhaserOn (10));
            press ("light.clear");

            beginTest ("Kreis laeuft um die aktuelle Position, die Mitte laesst sich verschieben");
            m.select ({ id[4], id[5] });
            set ("light.sel.pan", 0.3);
            press ("light.phaser.13");
            const int pan = parameter ("pan"), tilt = parameter ("tilt");
            const auto position = [&] (int what) { return *getParameter (m.getFixtures()[4], what); };
            double low = 1.0, high = 0.0, worst = 0.0;
            for (double b = 16.0; b < 24.0; b += 0.1)
            {
                at (b);
                low = juce::jmin (low, position (pan));
                high = juce::jmax (high, position (pan));
                worst = juce::jmax (worst, std::abs (std::hypot (position (pan) - 0.3, position (tilt) - 0.5) - 0.1));
            }
            near_ (low, 0.2);
            near_ (high, 0.4);
            expect (worst < 0.004, "Kreis unrund: " + juce::String (worst, 4));
            near_ (r.get ("light.sel.pan").get(), 0.3, 0.001);              // Regler zeigt die Mitte
            set ("light.sel.pan", 0.6);
            low = 1.0;
            for (double b = 24.0; b < 32.0; b += 0.1) { at (b); low = juce::jmin (low, position (pan)); }
            near_ (low, 0.5);
            expect (m.isPhaserOn (12));

            beginTest ("Phaser in Preset und Cue, Aenderung am Phaser wirkt ueberall");
            store ("light.preset.1");
            store ("light.exec.1.go");
            m.editCue (0, 0, "Kreis", 0.0, -1.0);
            press ("light.clear");
            near_ (position (pan), 0.5, 0.001);
            press ("light.exec.1.go");
            at (35.0);
            near_ (position (pan), 0.7);                                    // dritter Schritt (Pan ganz rechts) ist nach 3 Schlägen erreicht
            auto circle = m.getPhaser (12);
            circle.size = 0.2;
            m.setPhaser (12, circle, true);
            near_ (position (pan), 0.8);
            r.get ("light.speed").set (3.0);
            at (33.5);
            near_ (position (pan), 0.8);                                    // doppeltes Tempo: 67 statt 33,5 Schläge
            r.get ("light.speed").set (2.0);

            beginTest ("Ueberblendung zwischen Phaser und festem Wert");
            m.select ({ id[4], id[5] });
            set ("light.sel.pan", 0.0);
            set ("light.sel.pan", 0.1);
            store ("light.exec.1.go");
            m.editCue (0, 1, "Fest", 1.0, -1.0);
            press ("light.clear");
            at (42.0);
            press ("light.exec.1.go");
            at (43.0);
            near_ (position (pan), 0.5 * 0.8 + 0.5 * 0.1);                  // der Kreis läuft beim Überblenden weiter
            at (45.0);
            near_ (position (pan), 0.1, 0.001);
            press ("light.exec.1.off");
            at (48.0);

            beginTest ("Eigener Phaser aus Handwerten, Schritt fuer Schritt");
            m.select ({ id[4], id[5] });
            set ("light.sel.dimmer", 1.0);
            set ("light.sel.pan", 0.2);
            store ("light.phaser.20");
            set ("light.sel.pan", 0.8);
            store ("light.phaser.20");
            expect (m.getPhaser (19).steps.size() == 2 && ! m.getPhaser (19).relative && juce::approximatelyEqual (m.getPhaser (19).steps[1].values.at (0), 1.0));
            near_ (m.getPhaser (19).steps[1].values.at (pan), 0.8, 0.001);
            press ("light.phaser.20");
            at (49.999);
            near_ (position (pan), 0.2);
            store ("light.exec.2.go");
            press ("light.clear");
        }
        beginTest ("Show von 1.4.1 bekommt die Sound-Phaser auf freie Plaetze");
        {
            const auto old = juce::File::createTempFile ("licht-alt");
            old.createDirectory();
            { LightManager m (r, old); m.clearPhaser (firstSoundPhaser + 1); auto own = phaserTemplates()[0]; own.name = "Meiner"; m.setPhaser (firstSoundPhaser, own, true); }
            { LightManager m (r, old); expect (m.getPhaser (firstSoundPhaser + 1).isEmpty(), "Geleerter Platz kommt wieder"); }
            const auto file = old.getChildFile ("licht.json");
            const auto text = file.loadFileAsString();
            expect (text.contains ("\"phaserVorgaben\": 2"));
            file.replaceWithText (text.replace ("\"phaserVorgaben\": 2", "\"phaserVorgaben\": 0"));
            { LightManager m (r, old); expect (m.getPhaser (firstSoundPhaser).name == "Meiner" && m.getPhaser (firstSoundPhaser + 1).name == "Pegelanzeige"); }
            old.deleteRecursively();
        }
        beginTest ("Phaser ueberstehen Neustart, Loeschen laesst ein Standbild");
        {
            LightManager m (r, dir);
            m.clock = [&now] { return now; };
            expect (m.getPhaser (19).steps.size() == 2 && juce::exactlyEqual (m.getPhaser (12).size, 0.2) && m.getPhaser (0).name == "Lauflicht" && m.getPhaser (16).isEmpty());
            expect (m.getPhaser (firstSoundPhaser) == phaserTemplates()[firstSoundPhaser]);
            const auto& v = m.getExecutor (0).cues[0].look.at (id[5]).at ("Pan");
            expect (v.fx == Fx { 13, 1, 2 } && v.preset == 1);
            m.goTo (0, 0);
            m.clearPhaser (12);
            expect (m.getExecutor (0).cues[0].look.at (id[5]).at ("Pan").fx == Fx {} && m.getPreset (0).look.at (id[5]).at ("Pan").fx == Fx {});
            near_ (*getParameter (m.getFixtures()[4], parameter ("pan")), 0.6, 0.001);

            beginTest ("Licht zum Song: Einsaetze, Sprung, Songwechsel");
            m.select ({ id[0] });
            for (int i = 0; i < 3; ++i) { set ("light.sel.dimmer", 0.2 + 0.2 * i); expect (m.addCue (2).wasOk()); }
            press ("light.clear");
            const auto cue = [&m] (int i) { return m.getExecutor (2).cues[(size_t) i].id; };
            const int a = cue (0), b = cue (1), c = cue (2);
            m.moveCue (2, 0, 1);                                            // Einsätze meinen den Cue, nicht seinen Platz
            SongFollower follower (m);
            const std::vector<SongLight> song { { 10.0, 2, a }, { 20.0, 2, b }, { 30.0, 2, 0 } }, other { { 0.0, 3, 1 } }, same { { 0.0, 2, c } };
            m.off (0);
            follower.update (1, song, 5.0);
            expect (! m.isRunning (2));
            follower.update (1, song, 10.1);
            expectEquals (m.getExecutor (2).current, 1);
            m.goTo (2, 2);                                                  // von Hand weitergeschaltet: bleibt bis zum nächsten Einsatz
            follower.update (1, song, 11.0);
            expectEquals (m.getExecutor (2).current, 2);
            follower.update (1, song, 25.0);
            expectEquals (m.getExecutor (2).current, 0);
            follower.update (1, song, 12.0);                                // Rücksprung
            expectEquals (m.getExecutor (2).current, 1);
            follower.update (1, song, 31.0);
            expect (! m.isRunning (2));
            follower.update (1, song, 12.0);
            follower.update (2, same, 0.0);
            expectEquals (m.getExecutor (2).current, 2);
            follower.update (3, {}, 50.0);
            expect (! m.isRunning (2));
            juce::ignoreUnused (other);
        }
        dir.deleteRecursively();
    }

    /** Vom laufenden Deck bis zur Lampe, mit echter Bibliothek und Audio-Engine in Echtzeit. */
    void withMusic()
    {
        const auto dir = juce::File::createTempFile ("licht-musik");
        dir.createDirectory();
        const auto song = dir.getChildFile ("Klick.wav");
        {
            juce::AudioBuffer<float> x (2, 48000 * 40);
            x.clear();
            for (int beat = 0; beat < 84; ++beat)                           // 125 BPM ab 0,1 s
                for (int i = 0; i < 2000; ++i)
                    if (const int n = 4800 + beat * 23040 + i; n < x.getNumSamples())
                        for (int ch = 0; ch < 2; ++ch) x.setSample (ch, n, 0.8f * std::exp (-(float) i / 300.0f) * std::sin (0.03f * (float) i));
            std::unique_ptr<juce::OutputStream> s = song.createOutputStream();
            if (auto w = juce::WavAudioFormat().createWriterFor (s, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16))) w->writeFromAudioSampleBuffer (x, 0, x.getNumSamples());
        }
        testing::Rig rig;
        SettingsManager settings (dir.getChildFile ("settings.json"));
        const auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
        std::int64_t id = 0;
        {
            MusicLibrary library (dir.getChildFile ("library.db"));
            TrackLoader loader (*rig.engine, rig.registry, &library);
            NowPlaying title (rig.registry, *rig.engine, loader, library, settings);
            LightManager light (rig.registry, dir);
            LightSync sync (rig.registry, *rig.engine, loader, library, title, light);
            expect (light.add ("builtin:dimmer", "1 Kanal", "Lampe", 4, 0, 0).wasOk());
            for (const double v : { 0.3, 0.6 })
            {
                rig.c ("light.sel.dimmer").set (v);
                rig.registry.dispatchChanges();
                expect (light.addCue (0).wasOk());
            }
            for (int i = 0; i < 2; ++i) light.editCue (0, i, {}, 0.0, -1.0);
            rig.c ("light.clear").set (1.0);
            rig.registry.dispatchChanges();
            loader.load (0, song);
            for (int i = 0; i < 300 && (loader.getTrack (0) == nullptr || loader.isLoading (0) || loader.getTrack (0)->meta.bpm.load() <= 0.0); ++i) pump (20);
            const auto track = loader.getTrack (0);
            expect (track != nullptr);
            if (track == nullptr) return;
            id = track->libraryId;
            track->meta.bpm = 125.0;                                        // die Erkennung prüfen andere Tests
            track->meta.firstBeat = 0.1;
            library.setLights (id, { { 2.0, 0, light.getExecutor (0).cues[1].id }, { 0.5, 0, light.getExecutor (0).cues[0].id } });

            const auto play = [&] (double seconds)
            {
                const double start = juce::Time::getMillisecondCounterHiRes();
                for (int done = 0; done < (int) (seconds * 48000.0); done += 480)
                {
                    rig.run (480);
                    rig.registry.dispatchChanges();
                    while (juce::Time::getMillisecondCounterHiRes() < start + (done + 480) / 48.0) pump (1);
                }
            };
            beginTest ("Takt und Songlicht folgen dem laufenden Deck");
            rig.run (480);                                                  // das Deck übernimmt den Track im nächsten Audioblock
            rig.c ("deck.1.play").set (1.0);
            play (1.5);
            expect (std::abs (light.getTempo().getBpm() - 125.0) < 0.5, juce::String (light.getTempo().getBpm()) + " BPM");
            const auto compare = [&]
            {
                const auto p = rig.engine->deck (0).getPosition();
                const double beat = (p.frame / 48000.0 - 0.1) * 125.0 / 60.0;
                return std::abs (std::remainder (light.getTempo().at (p.timeMs).beats - beat, 4.0));
            };
            expect (compare() < 0.06, "Abweichung " + juce::String (compare(), 3) + " Schlaege");
            expect (light.getExecutor (0).current == 0, "Einsatz bei 0,5 s");
            {
                double loudest = 0.0;
                for (int i = 0; i < 25; ++i) { play (0.02); loudest = juce::jmax (loudest, light.moment().beat.sound[3]); }
                expect (loudest > 0.5, "Licht hoert das Deck nicht: " + juce::String (loudest, 2));
            }
            play (1.0);
            expect (light.getExecutor (0).current == 1, "Einsatz bei 2 s");
            rig.engine->deck (0).seek (48000.0 * 20.35);
            play (0.4);
            expect (compare() < 0.06, "Abweichung nach Sprung " + juce::String (compare(), 3));
            rig.engine->deck (0).seek (48000.0 * 1.0);
            play (0.3);
            expect (light.getExecutor (0).current == 0, "Ruecksprung");
            rig.c ("deck.1.play").set (0.0);
            play (0.5);
            const double before = light.getTempo().at (juce::Time::getMillisecondCounterHiRes()).beats;
            play (0.48);
            expect (std::abs (light.getTempo().at (juce::Time::getMillisecondCounterHiRes()).beats - before - 1.0) < 0.15, "Takt laeuft nach dem Stopp weiter");
        }
        beginTest ("Lichteinsaetze in der Bibliothek, aeltere Datenbank wird erweitert");
        {
            MusicLibrary library (dir.getChildFile ("library.db"));
            const auto l = library.getLights (id);
            expect (l.size() == 2 && juce::exactlyEqual (l[0].offset, 0.5) && juce::exactlyEqual (l[1].offset, 2.0));
        }
        {
            DatabaseManager d (dir.getChildFile ("library.db"));            // Stand von Version 1.2.0
            for (const std::int64_t at : { 1000, 2000, 100000000 })     // alte Historie: zwei Abende
                DatabaseManager::Statement (d, "INSERT INTO history (track_id, deck, played_at) VALUES (?, 0, ?)").bind (id).bind (juce::Time::currentTimeMillis() - 200000000 + at).run();
            DatabaseManager::Statement (d, "DROP TABLE track_lights").run();
            DatabaseManager::Statement (d, "DROP TABLE video_fits").run();
            for (auto* sql : { "DROP TABLE sessions", "DROP INDEX history_session", "ALTER TABLE history DROP COLUMN session_id", "ALTER TABLE tracks DROP COLUMN last_played",
                               "ALTER TABLE track_videos DROP COLUMN speed", "ALTER TABLE track_videos DROP COLUMN cuts", "ALTER TABLE track_videos DROP COLUMN fit" })
                DatabaseManager::Statement (d, sql).run();
            DatabaseManager::Statement (d, "PRAGMA user_version = 3").run();
        }
        {
            MusicLibrary library (dir.getChildFile ("library.db"));
            expect (library.find (id) != nullptr && library.getLights (id).empty());
            expect (library.getSessions().size() == 2 && library.getSessions()[1].tracks == 2 && library.find (id)->lastPlayed > 0, "alte Historie in Abende geteilt");
            library.setLights (id, { { 1.0, 7, 0 } });
            expectEquals ((int) library.getLights (id).size(), 1);
        }
        dir.deleteRecursively();

        beginTest ("Rechenzeit: 200 Lampen mit Phaser auf allen Farben");
        std::vector<Fixture> many;
        PhaserPool pool;
        pool[0] = phaserTemplates()[8];
        for (int i = 0; i < 200; ++i)
        {
            auto f = fromSlots ({ { "Dimmer" }, { "ColorAdd_R" }, { "ColorAdd_G" }, { "ColorAdd_B" }, { "Pan" }, { "PanFine" }, { "Tilt" }, { "TiltFine" } });
            f.id = i + 1;
            for (const int c : { 1, 2, 3 }) { f.touched[(size_t) c].state = Touch::hand; f.touched[(size_t) c].fx = { 1, i, 200 }; }
            bindWaves (f, pool);
            many.push_back (f);
        }
        const double start = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 100; ++i)
        {
            auto copy = many;
            compose (copy, {}, { 0.0, { i * 0.05, 120.0, false } });
        }
        const double each = (juce::Time::getMillisecondCounterHiRes() - start) / 100.0;
        logMessage (juce::String (each, 3) + " ms je Bild");
        expect (each < 5.0, juce::String (each, 2) + " ms je Bild");        // ein Bild dauert 25 ms
    }

    void layoutsAndMacros()
    {
        const auto dir = juce::File::createTempFile ("licht-layout");
        dir.createDirectory();
        ControlRegistry r;
        registerAllControls (r);
        double now = 1000.0;
        const auto press = [&r] (const juce::String& id) { r.get (id).set (1.0); r.dispatchChanges(); r.get (id).set (0.0); r.dispatchChanges(); r.dispatchChanges(); };
        const auto set = [&r] (const juce::String& id, double v) { r.get (id).set (v); r.dispatchChanges(); r.dispatchChanges(); };

        beginTest ("Layout: freie Plaetze, Anordnen, Auswahl in Zugrichtung");
        {
            Layout l;
            for (int i = 0; i < 200; ++i)
            {
                LayoutItem item;
                item.lamp = i + 1;
                item.area = freePlace (l, 70.0f, 80.0f);
                for (auto& o : l.items) expect (! o.area.intersects (item.area));
                l.items.push_back (item);
            }
            std::vector<int> all (200), twelve (12);
            std::iota (all.begin(), all.end(), 0);
            std::iota (twelve.begin(), twelve.end(), 0);
            const juce::Rectangle<float> canvas (0.0f, 0.0f, layoutWidth, layoutHeight);
            for (const auto how : { Arrangement::row, Arrangement::column, Arrangement::grid, Arrangement::circle })
            {
                auto many = l, few = l;
                arrange (many, all, how);
                for (auto& i : many.items) expect (canvas.expanded (0.1f).contains (i.area), "ausserhalb der Flaeche");
                few.items.resize (12);
                arrange (few, twelve, how);
                for (size_t a = 0; a < 12; ++a)
                    for (size_t b = 0; b < a; ++b) expect (how == Arrangement::column || ! few.items[a].area.reduced (0.1f).intersects (few.items[b].area.reduced (0.1f)), "Ueberlappung " + juce::String ((int) how));
            }
            Layout rows;
            for (int i = 0; i < 6; ++i)                                     // 1 2 3 / 4 5 6
            {
                LayoutItem item;
                item.lamp = i + 1;
                item.area = { 100.0f * (float) (i % 3), 100.0f * (float) (i / 3), 70.0f, 80.0f };
                rows.items.push_back (item);
            }
            expect (lampsInside (rows, { 0, 0 }, { 300, 90 }) == std::vector<int> { 1, 2, 3 });
            expect (lampsInside (rows, { 300, 90 }, { 0, 0 }) == std::vector<int> { 3, 2, 1 });
            expect (lampsInside (rows, { 0, 200 }, { 80, 0 }) == std::vector<int> { 4, 1 });
            expect (lampsInside (rows, { 0, 0 }, { 10, 10 }).empty());
            expect (! canvas.contains (juce::Rectangle<float> (5000.0f, -20.0f, 9000.0f, 1.0f)) && canvas.contains (keepInside ({ 5000.0f, -20.0f, 9000.0f, 1.0f })));
        }

        juce::String picture;
        std::vector<int> id;
        {
            LightManager m (r, dir);
            m.clock = [&now] { return now; };
            juce::String hint;
            m.onMessage = [&hint] (const juce::String& t) { hint = t; };
            const auto at = [&] (double ms) { now = ms; m.advance(); r.dispatchChanges(); };
            const auto dimmer = [&m] (int lamp) { return juce::roundToInt (100.0 * getParameter (m.getFixtures()[(size_t) lamp], 0).value_or (-1.0)); };
            expect (m.add ("builtin:drgb", juce::String::fromUTF8 ("4 Kanäle"), "PAR", 4, 0, 0).wasOk());
            for (auto& f : m.getFixtures()) id.push_back (f.id);

            beginTest ("Layout: Lampen aufnehmen, umschalten, entfernte Lampen verschwinden");
            m.select ({ id[2], id[0] });
            set ("light.store", 1.0);
            press ("light.layout.2");
            expect (m.getLayout (1).items.size() == 2 && m.getLayout (1).items[0].lamp == id[2] && ! r.get ("light.store").isOn() && m.getShownLayout() == 0);
            expect (m.addLamps (1, m.getSelection()).failed());
            press ("light.layout.2");
            expectEquals (m.getShownLayout(), 1);
            auto l = m.getLayout (1);
            l.name = "Club";
            l.items.push_back ({ ItemKind::control, 0, "light.macro.1", { 500, 500, 130, 70 }, "LOS", 0xffc83a3a, {} });
            l.items.push_back ({ ItemKind::control, 0, "light.strobe", {}, {}, 0, {} });         // nur von Hand
            l.items.push_back ({ ItemKind::control, 0, "gibt.es.nicht", {}, {}, 0, {} });
            l.items.push_back ({ ItemKind::lamp, 999, {}, {}, {}, 0, {} });
            m.setLayout (1, l);
            expectEquals ((int) m.getLayout (1).items.size(), 3);

            beginTest ("Layout: Bild wird verkleinert kopiert");
            juce::Image big (juce::Image::RGB, 2400, 1200, true, juce::SoftwareImageType());
            const auto source = dir.getChildFile ("Foto.png");
            {
                juce::FileOutputStream out (source);
                expect (juce::PNGImageFormat().writeImageToStream (big, out));
            }
            juce::MemoryBlock original, afterwards;
            source.loadFileAsData (original);
            expect (m.importImage (source, picture).wasOk());
            expect (picture.isNotEmpty() && juce::ImageFileFormat::loadFrom (m.getImageFile (picture)).getWidth() == 1920);
            expect (source.loadFileAsData (afterwards) && original == afterwards);
            const auto bad = dir.getChildFile ("kaputt.png");
            bad.replaceWithText ("kein Bild");
            juce::String none;
            expect (m.importImage (bad, none).failed() && none.isEmpty());
            l = m.getLayout (1);
            l.items.push_back ({ ItemKind::image, 0, {}, { 0, 0, 800, 400 }, {}, 0, picture });
            m.setLayout (1, l);

            beginTest ("Macro: Reihenfolge, Pausen, Abbrechen, SPEICHERN stoert nicht");
            m.select ({ id[0] });
            m.storeGroup (0, false);
            m.select ({ id[1] });
            m.storeGroup (1, false);
            // Gruppe 2 vor Gruppe 1: In der Registry steht sie dahinter, die Reihenfolge des Macros muss trotzdem gelten.
            m.setMacro (0, { {}, { { "light.group.2", 1.0, 0.0 }, { "light.sel.dimmer", 0.8, 0.0 }, { "light.group.1", 1.0, 0.0 }, { "light.sel.dimmer", 0.4, 0.05 }, { "light.sel.dimmer", 0.6, 0.0 },
                                   { "light.strobe", 1.0, 0.0 }, { "light.macro.1", 1.0, 0.0 }, { "light.exec.1.flash", 1.0, 0.0 } } });
            expect (m.getMacro (0).steps.size() == 5 && m.getMacro (0).name == "Macro 1" && juce::exactlyEqual (m.getMacro (0).steps[3].wait, shortestWait));
            set ("light.store", 1.0);
            press ("light.macro.1");
            expect (m.isMacroRunning (0) && dimmer (0) == 0);
            at (1000.0);
            expect (dimmer (1) == 80 && dimmer (0) == 40 && dimmer (2) == 0, juce::String (dimmer (0)) + " " + juce::String (dimmer (1)));
            expect (r.get ("light.store").isOn() && m.getGroup (0).ids == std::vector<int> { id[0] } && m.getGroup (1).ids == std::vector<int> { id[1] });
            set ("light.store", 0.0);
            at (1190.0);
            expect (dimmer (0) == 40 && m.isMacroRunning (0));
            at (1205.0);
            expect (dimmer (0) == 60 && ! m.isMacroRunning (0));
            press ("light.macro.1");
            at (1210.0);
            press ("light.macro.1");                                        // Abbruch in der Pause
            at (2000.0);
            expect (dimmer (0) == 40 && ! m.isMacroRunning (0));
            hint.clear();
            press ("light.macro.2");
            expect (hint.isNotEmpty() && ! m.isMacroRunning (1));

            m.setMacro (1, { "Umschalten", { { "light.blackout", 2.0, 0.0 }, { "light.exec.2.fader", 0.25, 0.0 } } });
            press ("light.macro.2");
            at (2010.0);
            expect (r.get ("light.blackout").isOn() && std::abs (r.get ("light.exec.2.fader").get() - 0.25) < 0.001);
            press ("light.macro.2");
            at (2020.0);
            expect (! r.get ("light.blackout").isOn());

            m.select ({ id[2] });
            m.removeSelected();
            expect (std::none_of (m.getLayout (1).items.begin(), m.getLayout (1).items.end(), [&] (auto& i) { return i.kind == ItemKind::lamp && i.lamp == id[2]; }) && m.getLayout (1).items.size() == 3);
        }
        beginTest ("Layouts und Macros ueberstehen den Neustart");
        {
            LightManager m (r, dir);
            const auto& l = m.getLayout (1);
            expect (l.name == "Club" && l.items.size() == 3 && m.getShownLayout() == 1);
            expect (l.items[1].control == "light.macro.1" && l.items[1].label == "LOS" && l.items[1].colour == 0xffc83a3a && l.items[1].area == juce::Rectangle<float> (500, 500, 130, 70));
            expect (l.items[2].kind == ItemKind::image && l.items[2].image == picture);
            expect (m.getMacro (0).steps.size() == 5 && m.getMacro (1).name == "Umschalten" && m.getLayout (0) == Layout {});
        }
        auto item = std::make_unique<juce::DynamicObject>();
        item->setProperty ("art", "bild");
        item->setProperty ("bild", "..\\..\\geheim.png");
        item->setProperty ("breite", "NaN");
        juce::Array<juce::var> list;
        list.add (juce::var (item.release()));
        list.add ("unsinn");
        list.add (juce::var());
        const auto odd = layoutFromVar (list);
        expect (odd.items.size() == 1 && ! odd.items[0].image.containsAnyOf ("\\/") && odd.items[0].area.getWidth() >= 20.0f);
        dir.deleteRecursively();
    }

    /** Die Überblendung rechnet der Sende-Thread, ohne dass jemand die Szene erneuert. */
    void fadeOnWire()
    {
        beginTest ("Ueberblendung kommt als Pakete an, Master und Fader wirken sofort");
        Receiver receiver;
        ControlRegistry r;
        registerAllControls (r);
        DmxOutput out (r);
        auto scene = std::make_shared<LightScene>();
        scene->config.target = "127.0.0.1";
        scene->config.port = receiver.port;
        scene->fixtures.push_back (fromSlots ({ { "Dimmer" }, { "Pan", 128 } }));
        r.get ("light.output").set (1.0);
        auto layer = makeLayer (scene->fixtures, {}, nullptr, { { 1, { { "Dimmer", { 1.0 } } } } }, PhaserPool {}, { juce::Time::getMillisecondCounterHiRes() + 100.0, {} });
        layer->durationMs = 500.0;
        layer->fader = &r.get ("light.exec.1.fader");
        scene->layers = { layer };
        out.setScene (scene);
        auto got = receiver.collect (800);
        int last = 0, steps = 0;
        bool rising = true;
        for (auto& p : got)
        {
            rising = rising && p[18] >= last && p[19] == 128;
            steps += p[18] != last;
            last = p[18];
        }
        expect (rising && steps >= 10 && last == 255, juce::String (steps) + " Stufen bis " + juce::String (last));
        r.get ("light.exec.1.fader").set (0.5);
        got = receiver.collect (200);
        expect (! got.empty() && got.back()[18] == 128);
        r.get ("light.blackout").set (1.0);
        got = receiver.collect (200);
        expect (! got.empty() && got.back()[18] == 0 && got.back()[19] == 128);

        beginTest ("Phaser laeuft auf dem Sende-Thread");
        r.get ("light.blackout").set (0.0);
        r.get ("light.exec.1.fader").set (1.0);
        Tempo tempo (r);
        tempo.follow (juce::Time::getMillisecondCounterHiRes(), 120.0, nullptr);
        auto moving = std::make_shared<LightScene> (*scene);
        moving->layers.clear();
        PhaserPool pool;
        pool[0] = phaserTemplates()[3];                                 // Welle, vier Schläge = 2 s
        moving->fixtures[0].dimmerTouched = {};
        moving->fixtures[0].touched[0].state = Touch::hand;
        moving->fixtures[0].touched[0].fx = { 1, 0, 1 };
        bindWaves (moving->fixtures[0], pool);
        moving->animated = true;
        moving->tempo = &tempo;
        out.setScene (moving);
        got = receiver.collect (2100);
        std::set<int> levels;
        for (auto& q : got) levels.insert (q[18]);
        expect (levels.size() > 40 && *levels.begin() < 5 && *levels.rbegin() > 250, juce::String (levels.size()) + " Stufen");
        r.get ("light.output").set (0.0);
        receiver.collect (200);                                         // tempo endet vor out
        out.setScene (nullptr);
    }

    void network()
    {
        for (const bool sacn : { false, true })
        {
            beginTest (juce::String ("Senden und Abmelden: ") + (sacn ? "sACN" : "Art-Net"));
            Receiver receiver;
            ControlRegistry r;
            registerAllControls (r);
            DmxOutput out (r);
            auto scene = std::make_shared<LightScene>();
            scene->config.sacn = sacn;
            scene->config.target = "127.0.0.1";
            scene->config.port = receiver.port;
            scene->config.cid = juce::Uuid().toString();
            auto f = fromSlots ({ { "Dimmer" }, { "Pan", 128 } });
            setParameter (f, 0, 1.0);
            scene->fixtures.push_back (f);
            out.setScene (scene);
            const size_t start = sacn ? 126 : 18;
            expect (receiver.collect (150).empty());                        // Ausgabe ist zu Beginn aus
            r.get ("light.output").set (1.0);
            auto got = receiver.collect (1500);
            expect (got.size() >= 45 && got.size() <= 62, juce::String (got.size()) + " Pakete");     // durchgehend 40 je Sekunde, auch ohne Änderung
            expect (! got.empty() && got[0][start] == 255 && got[0][start + 1] == 128);
            expect (out.getStatus().sending && out.getStatus().error.isEmpty());
            r.get ("light.blackout").set (1.0);
            got = receiver.collect (200);
            expect (! got.empty() && got.back()[start] == 0 && got.back()[start + 1] == 128);
            r.get ("light.blackout").set (0.0);
            receiver.collect (200);
            r.get ("light.output").set (0.0);
            got = receiver.collect (300);
            expect (got.size() >= (sacn ? 6u : 3u) && got.size() <= (sacn ? 8u : 5u) && got.back()[start] == 0 && got.back()[start + 1] == 128);
            if (sacn && ! got.empty()) expectEquals ((int) got.back()[112], 0x40);
            expect (! out.getStatus().sending);
        }

        beginTest ("Fehlender Netzwerkanschluss wird gemeldet");
        ControlRegistry r;
        registerAllControls (r);
        DmxOutput out (r);
        auto scene = std::make_shared<LightScene>();
        scene->config.adapter = "gibt es nicht";
        out.setScene (scene);
        r.get ("light.output").set (1.0);
        juce::Thread::sleep (200);
        expect (out.getStatus().error.isNotEmpty() && ! out.getStatus().sending);
    }
};

static LightTests lightTests;

/** Liest alle Fixtures eines Ordners und meldet, was nicht geht: DjingTests --fixtures <Ordner> */
int runFixtureTool (const juce::File& folder)
{
    int ok = 0, failed = 0, noLight = 0, unsafe = 0;
    std::map<juce::String, int> reasons;
    const auto start = juce::Time::getMillisecondCounterHiRes();
    for (const auto& e : juce::RangedDirectoryIterator (folder, true, "*.gdtf;*.xml;*.xmlp", juce::File::findFiles))
    {
        juce::String error;
        const auto t = readFixtureFile (e.getFile(), error);
        if (t == nullptr)
        {
            ++failed;
            if (reasons[error.upToFirstOccurrenceOf (":", false, false)]++ < 3) std::cout << e.getFile().getFileName() << ": " << error << std::endl;
            continue;
        }
        ++ok;
        for (auto& m : t->modes)
        {
            auto f = makeFixture (m);
            if (! setParameter (f, 0, 1.0)) ++noLight;
            for (auto& v : f.values) if (v == 0) v = 1;
            const auto dark = rendered (f, { 1.0, true });
            // Nach Blackout darf kein Dimmer- und kein Farbkanal mehr Licht machen.
            for (auto& c : m->channels)
                if (! c.functions.empty() && (c.functions[0].attribute == "Dimmer" || c.functions[0].attribute.startsWith ("ColorAdd_")))
                {
                    juce::uint32 raw = 0;
                    for (const int o : c.offsets) raw = (raw << 8) | dark[(size_t) o - 1];
                    const auto& fn = c.functions[0];
                    if (raw != (fn.physicalFrom > fn.physicalTo && fn.attribute == "Dimmer" ? fn.to : fn.from))
                    {
                        if (++unsafe <= 10) std::cout << "Blackout: " << e.getFile().getFileName() << " " << c.name << " = " << (int) raw << std::endl;
                        break;
                    }
                }
        }
    }
    std::cout << ok << " gelesen, " << failed << " abgelehnt, " << noLight << " Modi ohne Dimmer, " << unsafe << " nicht dunkel, "
              << juce::String ((juce::Time::getMillisecondCounterHiRes() - start) / juce::jmax (1, ok + failed), 2) << " ms je Datei" << std::endl;
    for (auto& [r, n] : reasons) std::cout << n << " x " << r << std::endl;
    return 0;
}

/** Zeigt Netzwerkanschlüsse und antwortende Art-Net-Geräte. */
int runNodeTool()
{
    for (auto& a : dj::light::NetAdapter::all()) std::cout << a.name << ": " << a.address << ", Broadcast " << a.broadcast << std::endl;
    juce::String error;
    const auto nodes = dj::light::findArtNodes (4000, [] { return false; }, error);
    if (error.isNotEmpty()) std::cout << error << std::endl;
    for (auto& n : nodes)
    {
        std::cout << n.address << "  " << n.shortName << " | " << n.longName << " | Universen:";
        for (const int o : n.outputs) std::cout << " " << o;
        std::cout << std::endl;
    }
    std::cout << nodes.size() << " Geraete" << std::endl;
    return nodes.empty() ? 1 : 0;
}
