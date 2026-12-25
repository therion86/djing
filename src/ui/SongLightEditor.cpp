#include "SongLightEditor.h"
#include "audio/AudioEngine.h"
#include "library/MusicLibrary.h"
#include "light/LightManager.h"

namespace dj
{
using namespace lightui;

static juce::String clockText (double s)
{
    const int whole = (int) s;
    return juce::String (whole / 60) + ":" + juce::String (whole % 60).paddedLeft ('0', 2) + "," + juce::String ((int) ((s - whole) * 10.0));
}

SongLightEditor::SongLightEditor (AudioServices& a, std::int64_t id) : audio (a), track (id), lights (a.library.getLights (id))
{
    list.setRowHeight (24);
    const auto* t = audio.library.find (id);
    offset.setSliderStyle (juce::Slider::LinearHorizontal);
    offset.setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 22);
    offset.setRange (0.0, juce::jmax (60.0, t != nullptr ? t->duration : 600.0), 0.01);
    offset.setTextValueSuffix (" s");
    offset.setColour (juce::Slider::thumbColourId, colours::accent);
    offset.onValueChange = [this]
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= getNumRows()) return;
        lights[(size_t) row].offset = offset.getValue();
        list.repaint();
        if (! offset.isMouseButtonDown()) store();
    };
    offset.onDragEnd = [this] { store(); };
    for (int i = 0; i < numLightExecutors; ++i)
    {
        const auto& e = audio.light.getExecutor (i);
        executor.addItem (juce::String (i + 1) + "  " + (e.cues.empty() ? juce::String ("leer") : e.name), i + 1);
    }
    executor.onChange = [this]
    {
        const int row = list.getSelectedRow(), e = executor.getSelectedId() - 1;
        if (row < 0 || row >= getNumRows() || e < 0) return;
        const auto& cues = audio.light.getExecutor (e).cues;
        lights[(size_t) row].executor = e;
        lights[(size_t) row].cue = cues.empty() ? 0 : cues.front().id;
        store();
    };
    cue.onChange = [this]
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= getNumRows() || cue.getSelectedId() <= 0) return;
        lights[(size_t) row].cue = cue.getSelectedId() - 1;
        store();
    };
    add.onClick = [this]
    {
        int e = 0;
        for (int i = numLightExecutors; --i >= 0;) if (! audio.light.getExecutor (i).cues.empty()) e = i;
        const auto& cues = audio.light.getExecutor (e).cues;
        lights.push_back ({ juce::jmax (0.0, deckPosition()), e, cues.empty() ? 0 : cues.front().id });
        list.updateContent();
        list.selectRow (getNumRows() - 1);
        store();
    };
    add.setTooltip (T8 ("Liegt der Song auf einem Deck, gilt dessen aktuelle Position"));
    remove.onClick = [this]
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= getNumRows()) return;
        lights.erase (lights.begin() + row);
        list.updateContent();
        list.selectRow (juce::jmin (row, getNumRows() - 1));
        store();
    };
    position.onClick = [this] { choosePosition(); };
    for (auto* c : std::initializer_list<juce::Component*> { &list, &add, &remove, &offset, &position, &executor, &cue }) addAndMakeVisible (c);
    setSize (640, 420);
    list.selectRow (0);
    showSelected();
}

double SongLightEditor::deckPosition() const
{
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        if (const auto t = audio.loader.getTrack (d); t != nullptr && t->libraryId == track) return audio.engine.deck (d).getPosition().frame / t->sampleRate;
    return -1.0;
}

void SongLightEditor::choosePosition()
{
    juce::PopupMenu m;
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        if (const auto t = audio.loader.getTrack (d); t != nullptr && t->libraryId == track)
        {
            const auto item = [&] (const juce::String& text, double seconds)
            {
                if (seconds >= 0.0) m.addItem (text + ":  " + clockText (seconds), [safe = SafePointer<SongLightEditor> (this), seconds] { if (safe != nullptr) safe->offset.setValue (seconds, juce::sendNotificationSync); });
            };
            item ("Aktuelle Position (Deck " + deckLetter (d) + ")", deckPosition());
            item ("Cue", t->meta.cue.load());
            for (int i = 0; i < numHotCues; ++i) item ("Hot Cue " + juce::String (i + 1), t->meta.hotCues[(size_t) i].load());
            break;
        }
    if (m.getNumItems() == 0) m.addItem ("Track zuerst auf ein Deck laden", false, false, [] {});
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (position));
}

void SongLightEditor::store()
{
    const int row = list.getSelectedRow();
    const auto selected = row >= 0 && row < getNumRows() ? lights[(size_t) row] : SongLight {};
    audio.library.setLights (track, lights);
    lights = audio.library.getLights (track);
    list.updateContent();
    for (int i = 0; i < getNumRows(); ++i)
        if (lights[(size_t) i] == selected) list.selectRow (i);
    list.repaint();
    showSelected();
}

void SongLightEditor::showSelected()
{
    const int row = list.getSelectedRow();
    const bool on = row >= 0 && row < getNumRows();
    for (auto* c : std::initializer_list<juce::Component*> { &remove, &offset, &position, &executor, &cue }) c->setEnabled (on);
    offset.setValue (on ? lights[(size_t) row].offset : 0.0, juce::dontSendNotification);
    executor.setSelectedId (on ? lights[(size_t) row].executor + 1 : 0, juce::dontSendNotification);
    cue.clear (juce::dontSendNotification);
    if (! on) return;
    cue.addItem ("Abspieler ausschalten", 1);
    for (auto& c : audio.light.getExecutor (lights[(size_t) row].executor).cues) cue.addItem (c.name, c.id + 1);
    cue.setTextWhenNothingSelected (T8 ("Cue gelöscht"));
    cue.setSelectedId (lights[(size_t) row].cue + 1, juce::dontSendNotification);
}

void SongLightEditor::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row >= getNumRows()) return;
    const auto& s = lights[(size_t) row];
    const auto& e = audio.light.getExecutor (s.executor);
    const int i = e.indexOf (s.cue);
    if (selected) g.fillAll (colours::accent.withAlpha (0.28f));
    g.setFont (uiFont (14.0f));
    g.setColour (colours::dimText);
    g.drawText (clockText (s.offset), 6, 0, 70, h, juce::Justification::centredLeft);
    g.setColour (s.cue > 0 && i < 0 ? colours::warning : colours::text);
    g.drawText ((e.name.isEmpty() ? "Abspieler " + juce::String (s.executor + 1) : e.name) + ":  " + (s.cue <= 0 ? juce::String ("aus") : i >= 0 ? e.cues[(size_t) i].name : T8 ("Cue gelöscht")), 80, 0, w - 86, h, juce::Justification::centredLeft, true);
}

void SongLightEditor::resized()
{
    auto area = getLocalBounds().reduced (14).withTrimmedTop (28);
    auto bottom = area.removeFromBottom (3 * 32);
    area.removeFromBottom (8);
    auto buttons = area.removeFromBottom (rowHeight);
    add.setBounds (buttons.removeFromLeft (170)); buttons.removeFromLeft (gap);
    remove.setBounds (buttons.removeFromLeft (110));
    area.removeFromBottom (gap);
    list.setBounds (area);
    const auto row = [&bottom] { return bottom.removeFromTop (32).withTrimmedLeft (110).reduced (0, 3); };
    auto r = row();
    position.setBounds (r.removeFromRight (120));
    offset.setBounds (r.withTrimmedRight (8));
    executor.setBounds (row().withWidth (320));
    cue.setBounds (row().withWidth (320));
}

void SongLightEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    auto area = getLocalBounds().reduced (14);
    g.setColour (colours::text);
    g.setFont (uiFont (15.0f, true));
    if (const auto* t = audio.library.find (track))
        g.drawText (t->stored.artist + (t->stored.artist.isEmpty() ? "" : " - ") + t->stored.title, area.removeFromTop (22), juce::Justification::centredLeft, true);
    g.setFont (uiFont (13.0f));
    for (auto [c, text] : { std::pair<juce::Component*, const char*> { &offset, "Stelle im Song" }, { &executor, "Abspieler" }, { &cue, "Startet" } })
        g.drawText (text, c->getBounds().withX (14).withWidth (104), juce::Justification::centredLeft);
}

void showSongLightEditor (AudioServices& audio, std::int64_t track, juce::Component* parent)
{
    if (audio.library.find (track) == nullptr) return;
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new SongLightEditor (audio, track));
    o.dialogTitle = "Licht zum Song";
    o.dialogBackgroundColour = colours::panel;
    o.componentToCentreAround = parent;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}
}
