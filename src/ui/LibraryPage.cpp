#include "LibraryPage.h"
#include "Theme.h"
#include "core/Text.h"

namespace dj
{
LibraryPage::LibraryPage (MusicLibrary& l) : library (l)
{
    add.setButtonText (T8 ("Ordner hinzufügen ..."));
    check.setButtonText (T8 ("Jetzt prüfen"));
    list.setRowHeight (40);
    list.setColour (juce::ListBox::backgroundColourId, colours::sunken);
    for (auto* c : std::initializer_list<juce::Component*> { &list, &add, &remove, &check })
        addAndMakeVisible (c);
    add.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T8 ("Musikordner wählen"), juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& c) { if (c.getResult() != juce::File()) addFolder (c.getResult()); });
    };
    remove.onClick = [this] { removeSelected(); };
    remove.setTooltip (T8 ("Der Ordner wird nicht mehr geprüft. Tracks und Dateien bleiben erhalten."));
    check.onClick = [this] { library.checkFolders(); };
    library.addChangeListener (this);
    refresh();
}

void LibraryPage::addFolder (const juce::File& f)
{
    const auto r = library.addFolder (f);
    error = r.getErrorMessage();
    refresh();
}

void LibraryPage::filesDropped (const juce::StringArray& paths, int, int)
{
    for (auto& p : paths)
        addFolder (juce::File (p));
}

void LibraryPage::removeSelected()
{
    if (const int row = list.getSelectedRow(); row >= 0 && row < getNumRows())
        library.removeFolder (library.getFolders()[(size_t) row].id);
}

void LibraryPage::refresh()
{
    remove.setEnabled (list.getSelectedRow() >= 0 && list.getSelectedRow() < getNumRows());
    check.setEnabled (getNumRows() > 0 && ! library.isChecking());
    list.repaint();
    repaint();
}

void LibraryPage::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row >= getNumRows())
        return;
    const auto& f = library.getFolders()[(size_t) row];
    if (selected)
        g.fillAll (colours::accent.withAlpha (0.28f));
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f));
    g.drawText (f.path, 10, 3, w - 20, h / 2 - 2, juce::Justification::centredLeft, true);
    g.setColour (f.available ? colours::dimText : colours::warning);
    g.setFont (uiFont (12.0f));
    g.drawText (f.available ? juce::String (f.tracks) + " Tracks" : T8 ("nicht erreichbar – Laufwerk angeschlossen?"), 10, h / 2, w - 20, h / 2 - 3, juce::Justification::centredLeft, true);
}

void LibraryPage::resized()
{
    auto area = getLocalBounds().reduced (16, 12);
    area.removeFromTop (44);
    area.removeFromBottom (48);
    auto buttons = area.removeFromBottom (26);
    area.removeFromBottom (8);
    list.setBounds (area);
    add.setBounds (buttons.removeFromLeft (170));
    buttons.removeFromLeft (8);
    remove.setBounds (buttons.removeFromLeft (110));
    check.setBounds (buttons.removeFromRight (130));
}

void LibraryPage::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().reduced (16, 12);
    g.setColour (colours::dimText);
    g.setFont (uiFont (13.0f));
    g.drawFittedText (T8 ("Djing prüft diese Ordner bei jedem Start im Hintergrund und übernimmt neue, geänderte, verschobene und gelöschte Dateien. "
                          "Cues, Grids und Notizen bleiben dabei erhalten, Musikdateien werden nie verändert."), area.removeFromTop (40), juce::Justification::topLeft, 2, 1.0f);

    juce::String text = error;
    if (text.isEmpty() && library.isImporting())
    {
        const auto [done, total] = library.getImportProgress();
        text = T8 ("Neue Dateien werden eingelesen: ") + juce::String (done) + " / " + juce::String (total);
    }
    else if (text.isEmpty() && library.isChecking())
        text = T8 ("Ordner werden geprüft ...");
    else if (const auto& r = library.getLastCheck(); text.isEmpty() && r.seconds >= 0.0 && getNumRows() > 0)
        text = T8 ("Zuletzt: ") + juce::String (r.files) + " Dateien in " + juce::String (r.seconds, 2) + T8 (" s geprüft, ") + r.text();
    g.setColour (error.isNotEmpty() ? colours::warning : colours::text);
    g.drawFittedText (text, area.removeFromBottom (40), juce::Justification::centredLeft, 2);
}
}
