#include "AudioSettingsPage.h"
#include "Theme.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
int& AudioSettingsPage::pairOf (AudioEngine::Routing& r, int output)
{
    return output == 0 ? r.master : output == 1 ? r.phones : output == 2 ? r.booth : r.decks[(size_t) (output - numInternal)];
}

AudioSettingsPage::AudioSettingsPage (ControlRegistry& r, AudioServices& a)
    : audio (a), ceiling (r, "mixer.limiter.ceiling", {}, colours::accent, BoundSlider::Style::horizontal)
{
    deleteSetup.setButtonText (T8 ("Löschen"));
    for (auto* c : std::initializer_list<juce::Component*> { &setup, &saveSetup, &deleteSetup, &type, &device, &rate, &buffer, &mixing, &rescan, &reconnect, &panel, &ceiling, &ceilingValue })
        addAndMakeVisible (c);
    for (int i = 0; i < numOutputs; ++i)
    {
        auto& o = outputs[(size_t) i];
        o.name = i == 0 ? "Master" : i == 1 ? T8 ("Kopfhörer") : i == 2 ? "Booth" : "Deck " + deckLetter (i - numInternal);
        o.pair.setTextWhenNothingSelected (T8 ("an diesem Gerät nicht vorhanden"));
        o.pair.onChange = [this, i, &o] { assign (i, o.pair.getSelectedId() - 2); };
        o.test.onClick = [this, &o] { audio.engine.playTestTone (o.pair.getSelectedId() - 2); };
        o.test.setTooltip ("Leiser Ton, erst linker, dann rechter Kanal");
        addChildComponent (o.pair);
        addChildComponent (o.test);
    }

    setup.setEditableText (true);
    setup.setTextWhenNothingSelected ("Name eingeben und speichern");
    setup.onChange = [this]
    {
        if (setup.getSelectedId() > 0)
        {
            error = audio.devices.loadSetup (setup.getText());
            refresh();
        }
    };
    saveSetup.onClick = [this] { if (const auto name = setup.getText().trim(); name.isNotEmpty()) audio.devices.saveSetup (name); };
    deleteSetup.onClick = [this] { audio.devices.deleteSetup (setup.getText()); };

    const auto changed = [this] (auto modify) { auto c = audio.devices.getConfig(); modify (c); apply (c); };
    type.onChange = [this]
    {
        // Nur den Treiber anzeigen; geöffnet wird erst nach Auswahl eines Geräts.
        const auto names = audio.devices.getDeviceNames (type.getText());
        device.clear (juce::dontSendNotification);
        device.addItemList (names, 1);
        if (type.getText() == audio.devices.getConfig().type)
            device.setText (audio.devices.getConfig().device, juce::dontSendNotification);
        else
            device.setTextWhenNothingSelected (names.isEmpty() ? T8 ("keine Geräte") : T8 ("Gerät wählen …"));
    };
    device.onChange = [this]
    {
        AudioDevices::Config c;
        c.type = type.getText();
        c.device = device.getText();
        c.routing.external = audio.devices.getConfig().routing.external;
        apply (c);
    };
    rate.onChange   = [this, changed] { changed ([this] (auto& c) { c.sampleRate = rate.getSelectedId(); }); };
    buffer.onChange = [this, changed] { changed ([this] (auto& c) { c.bufferSize = buffer.getSelectedId(); }); };
    mixing.addItem ("Internal: Djing mischt (Master, Booth)", 1);
    mixing.addItem ("External: Decks einzeln an einen DJ-Mixer", 2);
    mixing.onChange = [this, changed] { changed ([this] (auto& c) { c.routing.external = mixing.getSelectedId() == 2; }); };

    rescan.onClick = [this] { audio.devices.rescan(); };
    const auto reopen = [this] { error = audio.devices.reopen(); refresh(); };
    reconnect.onClick = reopen;
    panel.onClick = [this, reopen] { if (auto* d = audio.devices.getDevice()) if (d->showControlPanel()) reopen(); };

    ceilingValue.setFont (uiFont (13.0f));
    const auto showCeiling = [this] (double v) { ceilingValue.setText (juce::String (v, 1) + " dB", juce::dontSendNotification); };
    showCeiling (r.get ("mixer.limiter.ceiling").get());
    ceilingSubscription = r.subscribe ("mixer.limiter.ceiling", showCeiling);

    audio.devices.addChangeListener (this);
    refresh();
    startTimer (500);
}

AudioSettingsPage::~AudioSettingsPage() { audio.devices.removeChangeListener (this); }

void AudioSettingsPage::assign (int output, int pair)
{
    auto c = audio.devices.getConfig();
    const bool external = output >= numInternal;
    // Ein Ausgangspaar gehört genau einem Signal; das zuletzt gewählte gewinnt.
    for (int i = external ? numInternal : 0; i < (external ? numOutputs : numInternal); ++i)
        if (auto& p = pairOf (c.routing, i); i == output)
            p = pair;
        else if (p == pair)
            p = -1;
    apply (c);
}

void AudioSettingsPage::apply (AudioDevices::Config c)
{
    error = audio.devices.apply (c);
    refresh();
}

void AudioSettingsPage::refresh()
{
    const auto quiet = juce::dontSendNotification;
    auto config = audio.devices.getConfig();
    for (auto* box : { &type, &device, &rate, &buffer })
        box->clear (quiet);

    if (! setup.hasKeyboardFocus (true))
    {
        const auto names = audio.devices.getSetupNames();
        setup.clear (quiet);
        setup.addItemList (names, 1);
        if (const int i = names.indexOf (audio.devices.getSetupName()); i >= 0)
            setup.setSelectedId (i + 1, quiet);
    }
    deleteSetup.setEnabled (audio.devices.getSetupNames().contains (audio.devices.getSetupName()));

    type.addItemList (audio.devices.getTypeNames(), 1);
    type.setText (config.type, quiet);
    device.addItemList (audio.devices.getDeviceNames (config.type), 1);
    device.setText (config.device, quiet);
    mixing.setSelectedId (config.routing.external ? 2 : 1, quiet);

    auto* d = audio.devices.isRunning() ? audio.devices.getDevice() : nullptr;
    juce::StringArray names;
    if (d != nullptr)
    {
        for (auto r : d->getAvailableSampleRates())
            rate.addItem (juce::String (juce::roundToInt (r)) + " Hz", juce::roundToInt (r));
        rate.setSelectedId (juce::roundToInt (d->getCurrentSampleRate()), quiet);

        for (auto b : d->getAvailableBufferSizes())
            buffer.addItem (juce::String (b) + " Samples (" + juce::String (1000.0 * b / d->getCurrentSampleRate(), 1) + " ms)", b);
        buffer.setSelectedId (d->getCurrentBufferSizeSamples(), quiet);
        names = d->getOutputChannelNames();
    }
    for (int i = 0; i < numOutputs; ++i)
    {
        auto& o = outputs[(size_t) i];
        const bool used = config.routing.external == (i >= numInternal);
        const int pair = pairOf (config.routing, i);
        o.pair.clear (quiet);
        o.pair.addItem ("aus", 1);
        for (int p = 0; p * 2 < names.size(); ++p)
            o.pair.addItem ("Ausgang " + AudioDevices::pairName (p) + "  (" + names[p * 2] + ")", p + 2);
        o.pair.setSelectedId (pair < 0 || pair * 2 < names.size() ? pair + 2 : 0, quiet);
        o.pair.setVisible (used);
        o.test.setVisible (used);
        o.pair.setEnabled (d != nullptr);
        o.test.setEnabled (d != nullptr && pair >= 0 && pair * 2 < names.size());
    }
    for (auto* c : std::initializer_list<juce::Component*> { &rate, &buffer })
        c->setEnabled (d != nullptr);
    panel.setEnabled (d != nullptr && d->hasControlPanel());
    resized();
    repaint();
}

void AudioSettingsPage::resized()
{
    auto area = getLocalBounds().reduced (16, 10);
    labels.clear();
    const auto row = [this, &area] (const juce::String& name)
    {
        labels.emplace_back (name, area.getY());
        auto r = area.removeFromTop (26);
        area.removeFromTop (5);
        return r.withTrimmedLeft (130);
    };
    const auto withButton = [&row] (const juce::String& name, juce::ComboBox& box, juce::Button& button)
    {
        auto r = row (name);
        button.setBounds (r.removeFromRight (110));
        r.removeFromRight (8);
        box.setBounds (r);
    };
    auto r = row ("Audio-Setup");
    deleteSetup.setBounds (r.removeFromRight (80));
    r.removeFromRight (6);
    saveSetup.setBounds (r.removeFromRight (90));
    r.removeFromRight (8);
    setup.setBounds (r);
    withButton ("Treiber", type, rescan);
    withButton (T8 ("Gerät"), device, reconnect);
    withButton ("Abtastrate", rate, panel);
    buffer.setBounds (row ("Puffer").withTrimmedRight (118));
    mixing.setBounds (row ("Mixing").withTrimmedRight (118));
    for (auto& o : outputs)
        if (o.pair.isVisible())
            withButton (o.name, o.pair, o.test);
    const bool internal = outputs[0].pair.isVisible();
    ceiling.setVisible (internal);
    ceilingValue.setVisible (internal);
    if (internal)
    {
        r = row ("Limiter-Schwelle");
        ceilingValue.setBounds (r.removeFromRight (110));
        r.removeFromRight (8);
        ceiling.setBounds (r);
    }
}

void AudioSettingsPage::paint (juce::Graphics& g)
{
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f));
    for (auto& [name, y] : labels)
        g.drawText (name, 16, y, 126, 26, juce::Justification::centredLeft);
    auto area = getLocalBounds().reduced (16, 10).withTop (labels.empty() ? 0 : labels.back().second + 34);

    juce::String info;
    auto* d = audio.devices.getDevice();
    const auto& routing = audio.devices.getConfig().routing;
    if (audio.devices.isRunning() && d != nullptr)
    {
        const auto stats = audio.engine.getStats();
        const auto outs = d->getOutputChannelNames(), ins = d->getInputChannelNames();
        info << "Latenz " << juce::String (audio.devices.getLatencyMs(), 1) << " ms, Audio-Last " << juce::String (stats.load * 100.0f, 1) << " %, Aussetzer " << stats.dropouts << "\n"
             << outs.size() << T8 (" Ausgänge: ") << outs.joinIntoString (", ") << "\n"
             << ins.size() << T8 (" Eingänge") << (ins.isEmpty() ? juce::String() : ": " + ins.joinIntoString (", ")) << "\n";
        if (routing.external)
            info << T8 ("Fader, Crossfader, Limiter und Vorhören übernimmt der DJ-Mixer. EQ, Filter und Effekte in Djing wirken weiter.");
        else if (outs.size() < 4)
            info << T8 ("Für Kopfhörer-Cue wird eine Soundkarte mit mindestens 4 Ausgängen benötigt.");
    }
    if (error.isNotEmpty())
    {
        g.setColour (colours::warning);
        g.drawFittedText (error, area.removeFromTop (36), juce::Justification::topLeft, 2);
    }
    g.setColour (colours::dimText);
    g.setFont (uiFont (12.5f));
    g.drawFittedText (info, area, juce::Justification::topLeft, 8, 1.0f);
}
}
