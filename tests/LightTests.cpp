#include "core/ControlCatalog.h"
#include "light/LightManager.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>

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
            expect (got.size() >= 4 && got.size() <= 6, juce::String (got.size()) + " Pakete");     // 3 Wiederholungen, dann alle 800 ms
            expect (! got.empty() && got[0][start] == 255 && got[0][start + 1] == 128);
            expect (out.getStatus().sending && out.getStatus().error.isEmpty());
            r.get ("light.blackout").set (1.0);
            got = receiver.collect (200);
            expect (! got.empty() && got[0][start] == 0 && got[0][start + 1] == 128);
            r.get ("light.blackout").set (0.0);
            receiver.collect (200);
            r.get ("light.output").set (0.0);
            got = receiver.collect (300);
            expect (got.size() == (sacn ? 6u : 3u) && got.back()[start] == 0 && got.back()[start + 1] == 128);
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
