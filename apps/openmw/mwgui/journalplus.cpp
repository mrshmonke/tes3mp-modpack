#include "journalplus.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <MyGUI_EditBox.h>
#include <MyGUI_InputManager.h>
#include <MyGUI_TextBox.h>

#include <components/debug/debuglog.hpp>
#include <components/misc/stringops.hpp>
#include <components/misc/utf8stream.hpp>
#include <components/widgets/imagebutton.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/journal.hpp"
#include "../mwbase/windowmanager.hpp"
#include "../mwbase/world.hpp"

#include "../mwworld/class.hpp"
#include "../mwworld/ptr.hpp"

#include "../mwmp/JournalPlus.hpp"

#include "bookpage.hpp"
#include "journalbooks.hpp"
#include "journalviewmodel.hpp"

/*
    The better journal. Layout (files/mygui/openmw_journal_plus.layout):

      left page   tabs (Active, Shared, Finished, All), a line to type in to find a quest, the quest index, a line of
                  options (sort order; quests started by one player) and, at the bottom, the three views
                  (Quests, Diary, Topics)
      right page  the picked quest: its name, who started it and who shares it (when the server says), then its
                  entries, newest first. Words in blue are topics, as in the stock journal.

    The Diary view is the stock journal: every entry in the order it was written, over both pages.
    The Topics view lists the topics by first letter on the left page and shows the picked one on the right.

    Everything on the pages is typeset book text (BookTypesetter), so it has the journal's own font and ink; the things
    to click are hyper-links, each with a number that says what it is (see the Link constants).
*/

namespace
{
    const char* const TabsStrip = "TabsStrip";
    const char* const SearchHint = "SearchHint";
    const char* const SearchEdit = "SearchEdit";
    const char* const SearchLine = "SearchLine";
    const char* const IndexPage = "IndexPage";
    const char* const OptionsStrip = "OptionsStrip";
    const char* const ViewsStrip = "ViewsStrip";
    const char* const IndexNavStrip = "IndexNavStrip";
    const char* const LeftBookPage = "LeftBookPage";
    const char* const RightBookPage = "RightBookPage";
    const char* const PrevPageBTN = "PrevPageBTN";
    const char* const NextPageBTN = "NextPageBTN";
    const char* const CloseBTN = "CloseBTN";
    const char* const JournalBTN = "JournalBTN";
    const char* const PageNum = "PageNum";

    const int PageWidth = 374;
    const int PageHeight = 499;
    const int IndexHeight = 414;
    const int StripHeight = 22;

    // what a clicked link means
    enum Link
    {
        Link_Tab = 1,            // + tab number
        Link_Sort = 10,
        Link_Starter = 11,
        Link_View = 20,          // + view number
        Link_IndexPrev = 30,
        Link_IndexNext = 31,
        Link_Row = 1000,         // + row number (quests view), + topic number (topics view)
        Link_Letter = 100000     // + position in the letters shown
    };

    enum Tab { Tab_Active, Tab_Shared, Tab_Finished, Tab_All, Tab_Count };
    enum View { View_Quests, View_Diary, View_Topics, View_Count };

    const char* const TabNames[Tab_Count] = { "Active", "Shared", "Finished", "All" };
    const char* const ViewNames[View_Count] = { "Quests", "Diary", "Topics" };

    const MyGUI::Colour Ink (0.f, 0.f, 0.f);
    const MyGUI::Colour Red (0.60f, 0.f, 0.f);
    const MyGUI::Colour Faded (0.36f, 0.26f, 0.14f);
    const MyGUI::Colour LinkInk (0.16f, 0.10f, 0.04f);
    const MyGUI::Colour LinkOver (0.62f, 0.30f, 0.06f);
    const MyGUI::Colour LinkPressed (0.80f, 0.45f, 0.10f);
    const MyGUI::Colour DoneInk (0.42f, 0.36f, 0.28f);

    typedef MWGui::BookTypesetter Typesetter;
    typedef MWGui::TypesetBook::Ptr Book;

    Typesetter::Utf8Span span (const std::string& text)
    {
        Typesetter::Utf8Point begin = reinterpret_cast<Typesetter::Utf8Point> (text.c_str());
        return Typesetter::Utf8Span (begin, begin + text.size());
    }

    struct Row
    {
        bool mServer = false;        // a server quest (not in the game's own journal)
        std::string mKey;            // "q:<name>" or "s:<id>": what is remembered about it
        std::string mName;
        bool mFinished = false;
        int mLatest = -1;            // how recent its newest entry is (bigger = newer)
        int mStamp = 0;              // changes when the quest does (entry count, or a hash of a server quest's step line)
        std::string mStarter;
        std::string mShared;
        std::string mText;           // server quests: what to do now
        bool mNew = false;           // changed since the player last opened it
        bool mNewWhenOpened = false; // the same, as it was when the index was last sorted (keeps rows from jumping)
    };

    struct TopicRow
    {
        std::string mName;
        intptr_t mId;
        Utf8Stream::UnicodeChar mLetter;
    };

    struct JournalPlusImpl : MWGui::JournalBooks, MWGui::JournalPlusWindow
    {
        std::string mUserDataPath;

        View mView = View_Quests;
        Tab mTab = Tab_Active;
        bool mSortAZ = false;
        std::string mStarterFilter;      // empty = anyone
        std::string mSearch;             // lower case

        std::vector<Row> mRows;          // every quest
        std::vector<size_t> mShown;      // the rows in the index now, in order
        std::string mSelected;           // key of the quest on the right page

        std::vector<TopicRow> mTopics;
        std::vector<Utf8Stream::UnicodeChar> mLetters;
        Utf8Stream::UnicodeChar mLetter = 0;
        std::vector<size_t> mShownTopics;

        Book mIndexBook;
        size_t mIndexPage = 0;
        std::set<std::string> mStickyNew;   // keys of the rows that were new when the book was opened

        Book mRightBook;                 // quests and topics views: the right page
        size_t mRightPage = 0;
        Book mBackBook;                  // the quest that was showing before a topic link was clicked
        size_t mBackPage = 0;

        Book mDiaryBook;                 // diary view: both pages
        size_t mDiaryPage = 0;

        std::map<std::string, int> mSeen;
        std::string mSeenOwner;          // the character mSeen belongs to
        bool mSeenFirstTime = false;

        unsigned int mRevision = 0;
        size_t mJournalSize = 0;
        bool mOpen = false;

        template <typename T>
        T* get (const char* name)
        {
            T* widget;
            WindowBase::getWidget (widget, name);
            return widget;
        }

        MWGui::BookPage* page (const char* name)
        {
            return get<MWGui::BookPage> (name);
        }

        void show (const char* name, bool visible)
        {
            get<MyGUI::Widget> (name)->setVisible (visible);
        }

        JournalPlusImpl (MWGui::JournalViewModel::Ptr model, ToUTF8::FromType encoding, const std::string& userDataPath)
            : JournalBooks (model, encoding), JournalPlusWindow(), mUserDataPath (userDataPath)
        {
            setPageSize (PageWidth, PageHeight);

            adjustButton (PrevPageBTN);
            adjustButton (NextPageBTN);
            adjustButton (CloseBTN);
            adjustButton (JournalBTN);

            // the close and "journal" (back) buttons end at the same right edge whatever their art's width
            MyGUI::Widget* close = get<MyGUI::Widget> (CloseBTN);
            MyGUI::Widget* back = get<MyGUI::Widget> (JournalBTN);
            const int right = 928;
            close->setPosition (right - close->getWidth(), close->getTop());
            back->setPosition (right - back->getWidth(), back->getTop());

            get<MyGUI::Widget> (PrevPageBTN)->eventMouseButtonClick += MyGUI::newDelegate (this, &JournalPlusImpl::notifyPrevPage);
            get<MyGUI::Widget> (NextPageBTN)->eventMouseButtonClick += MyGUI::newDelegate (this, &JournalPlusImpl::notifyNextPage);
            close->eventMouseButtonClick += MyGUI::newDelegate (this, &JournalPlusImpl::notifyClose);
            back->eventMouseButtonClick += MyGUI::newDelegate (this, &JournalPlusImpl::notifyBack);

            // the pages too: a click on one gives it the keyboard
            for (const char* name : { PrevPageBTN, NextPageBTN, CloseBTN, JournalBTN, TabsStrip, OptionsStrip, ViewsStrip, IndexNavStrip,
                IndexPage, LeftBookPage, RightBookPage })
                get<MyGUI::Widget> (name)->eventKeyButtonPressed += MyGUI::newDelegate (this, &JournalPlusImpl::notifyKeyPress);

            page (TabsStrip)->adviseLinkClicked (std::bind (&JournalPlusImpl::notifyStripLink, this, std::placeholders::_1));
            page (OptionsStrip)->adviseLinkClicked (std::bind (&JournalPlusImpl::notifyStripLink, this, std::placeholders::_1));
            page (ViewsStrip)->adviseLinkClicked (std::bind (&JournalPlusImpl::notifyStripLink, this, std::placeholders::_1));
            page (IndexNavStrip)->adviseLinkClicked (std::bind (&JournalPlusImpl::notifyStripLink, this, std::placeholders::_1));
            page (IndexPage)->adviseLinkClicked (std::bind (&JournalPlusImpl::notifyIndexLink, this, std::placeholders::_1));
            page (LeftBookPage)->adviseLinkClicked (std::bind (&JournalPlusImpl::notifyTopicLink, this, std::placeholders::_1));
            page (RightBookPage)->adviseLinkClicked (std::bind (&JournalPlusImpl::notifyTopicLink, this, std::placeholders::_1));

            page (IndexPage)->eventMouseWheel += MyGUI::newDelegate (this, &JournalPlusImpl::notifyIndexWheel);
            page (LeftBookPage)->eventMouseWheel += MyGUI::newDelegate (this, &JournalPlusImpl::notifyBookWheel);
            page (RightBookPage)->eventMouseWheel += MyGUI::newDelegate (this, &JournalPlusImpl::notifyBookWheel);

            MyGUI::EditBox* search = get<MyGUI::EditBox> (SearchEdit);
            search->eventEditTextChange += MyGUI::newDelegate (this, &JournalPlusImpl::notifySearchChanged);
            search->eventKeySetFocus += MyGUI::newDelegate (this, &JournalPlusImpl::notifySearchFocus);
            search->eventKeyLostFocus += MyGUI::newDelegate (this, &JournalPlusImpl::notifySearchFocus);
            search->eventEditSelectAccept += MyGUI::newDelegate (this, &JournalPlusImpl::notifySearchAccept);
            get<MyGUI::TextBox> (SearchHint)->setCaption ("Click here and type to find a quest...");

            center();
        }

        // ---------------------------------------------------------------------------------------------------------
        // What the player has already looked at ("new since you last looked"), kept in one small file per character
        // ---------------------------------------------------------------------------------------------------------

        std::string playerName () const
        {
            MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
            return player.isEmpty() ? std::string() : player.getClass().getName (player);
        }

        std::string seenFile (const std::string& owner) const
        {
            std::string safe;
            for (char c : Misc::StringUtils::lowerCase (owner))
                safe += ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) ? c : '_';
            return mUserDataPath + "/journal_seen_" + safe + ".txt";
        }

        void loadSeen ()
        {
            const std::string owner = playerName();
            if (owner == mSeenOwner && !mSeenOwner.empty())
                return;
            mSeenOwner = owner;
            mSeen.clear();
            mSortAZ = false;
            mSeenFirstTime = true;

            std::ifstream in (seenFile (owner).c_str());
            if (!in.is_open())
                return;
            mSeenFirstTime = false;
            std::string line;
            while (std::getline (in, line))
            {
                if (!line.empty() && line[line.size() - 1] == '\r')
                    line.erase (line.size() - 1);
                if (line == "sort=az")
                    mSortAZ = true;
                std::string::size_type tab = line.find ('\t');
                if (tab == std::string::npos)
                    continue;
                mSeen[line.substr (tab + 1)] = atoi (line.substr (0, tab).c_str());
            }
        }

        void saveSeen ()
        {
            if (mSeenOwner.empty())
                return;
            std::ofstream out (seenFile (mSeenOwner).c_str(), std::ios::trunc);
            if (!out.is_open())
            {
                Log(Debug::Warning) << "Journal: can't write " << seenFile (mSeenOwner);
                return;
            }
            out << (mSortAZ ? "sort=az" : "sort=new") << "\n";
            for (const auto& item : mSeen)
                out << item.second << "\t" << item.first << "\n";
        }

        // ---------------------------------------------------------------------------------------------------------
        // The quests
        // ---------------------------------------------------------------------------------------------------------

        void gatherRows ()
        {
            mRows.clear();

            mModel->visitQuestInfos ([this] (const MWGui::JournalViewModel::QuestInfo& info)
            {
                Row row;
                row.mKey = "q:" + info.mName;
                row.mName = info.mName;
                row.mFinished = info.mFinished;
                row.mLatest = info.mLatest;
                row.mStamp = info.mEntries;
                for (const std::string& topic : info.mTopics)
                {
                    const mwmp::JournalPlus::QuestNote* note = mwmp::JournalPlus::findNote (topic);
                    if (!note)
                        continue;
                    if (row.mStarter.empty())
                        row.mStarter = note->starter;
                    if (row.mShared.empty())
                        row.mShared = note->shared;
                }
                mRows.push_back (row);
            });

            // server quests count as newer than anything in the journal, in the order the server listed them
            int latest = 1000000;
            for (const mwmp::JournalPlus::ServerQuest& quest : mwmp::JournalPlus::getServerQuests())
            {
                Row row;
                row.mServer = true;
                row.mKey = "s:" + quest.id;
                row.mName = quest.name;
                row.mFinished = quest.finished;
                row.mLatest = quest.finished ? -1 : latest--;
                // "new" when the step changes or it finishes, not each time a counter or a clock below the step line ticks
                const std::string step = quest.text.substr (0, quest.text.find ('\n')) + (quest.finished ? "|f" : "|a");
                unsigned int hash = 2166136261u;
                for (unsigned char c : step)
                    hash = (hash ^ c) * 16777619u;
                row.mStamp = static_cast<int> (hash % 1000000) + 1;
                row.mStarter = quest.starter;
                row.mShared = quest.shared;
                row.mText = quest.text;
                mRows.push_back (row);
            }

            bool changed = false;
            for (Row& row : mRows)
            {
                auto seen = mSeen.find (row.mKey);
                if (mSeenFirstTime)
                {
                    // the first time this character opens the new journal nothing is "new": start from here
                    mSeen[row.mKey] = row.mStamp;
                    changed = true;
                }
                else
                    row.mNew = seen == mSeen.end() || seen->second != row.mStamp;
                // what was new when the book opened stays under "New" until it is closed or the tab changes, also
                // when the list is gathered again (the server's notes arrive a moment after opening)
                if (row.mNew)
                    mStickyNew.insert (row.mKey);
                row.mNewWhenOpened = row.mNew || mStickyNew.count (row.mKey) > 0;
            }
            if (mSeenFirstTime || changed)
            {
                mSeenFirstTime = false;
                saveSeen();
            }

            mRevision = mwmp::JournalPlus::getRevision();
            const MWBase::Journal* journal = MWBase::Environment::get().getJournal();
            mJournalSize = std::distance (journal->begin(), journal->end());
        }

        bool inTab (const Row& row) const
        {
            switch (mTab)
            {
                case Tab_Active: return !row.mFinished;
                case Tab_Shared: return !row.mShared.empty();
                case Tab_Finished: return row.mFinished;
                default: return true;
            }
        }

        int countTab (Tab tab) const
        {
            int count = 0;
            for (const Row& row : mRows)
            {
                if (tab == Tab_Active ? !row.mFinished : tab == Tab_Shared ? !row.mShared.empty()
                    : tab == Tab_Finished ? row.mFinished : true)
                    ++count;
            }
            return count;
        }

        /// which quests the index lists, and in what order
        void pickRows ()
        {
            mShown.clear();
            for (size_t i = 0; i < mRows.size(); ++i)
            {
                const Row& row = mRows[i];
                if (!inTab (row))
                    continue;
                if (!mStarterFilter.empty() && !Misc::StringUtils::ciEqual (row.mStarter, mStarterFilter))
                    continue;
                if (!mSearch.empty() && Misc::StringUtils::lowerCase (row.mName).find (mSearch) == std::string::npos)
                    continue;
                mShown.push_back (i);
            }

            std::stable_sort (mShown.begin(), mShown.end(), [this] (size_t a, size_t b)
            {
                const Row& left = mRows[a];
                const Row& right = mRows[b];
                if (mSortAZ)
                    return Misc::StringUtils::lowerCase (left.mName) < Misc::StringUtils::lowerCase (right.mName);
                if (left.mNewWhenOpened != right.mNewWhenOpened)
                    return left.mNewWhenOpened;
                if (mTab == Tab_All && left.mFinished != right.mFinished)
                    return !left.mFinished;
                if (left.mLatest != right.mLatest)
                    return left.mLatest > right.mLatest;
                return Misc::StringUtils::lowerCase (left.mName) < Misc::StringUtils::lowerCase (right.mName);
            });
        }

        Row* selectedRow ()
        {
            for (Row& row : mRows)
            {
                if (row.mKey == mSelected)
                    return &row;
            }
            return nullptr;
        }

        std::vector<std::string> starters () const
        {
            std::set<std::string> names;
            for (const Row& row : mRows)
            {
                if (!row.mStarter.empty())
                    names.insert (row.mStarter);
            }
            return std::vector<std::string> (names.begin(), names.end());
        }

        // ---------------------------------------------------------------------------------------------------------
        // The left page
        // ---------------------------------------------------------------------------------------------------------

        Typesetter::Style* link (Typesetter::Ptr typesetter, Typesetter::Style* base, intptr_t id, bool done = false)
        {
            return typesetter->createHotStyle (base, done ? DoneInk : LinkInk, LinkOver, LinkPressed, id);
        }

        /// a one-line strip of words to click; the current one is red and not a link
        Book wordStrip (int width, const std::vector<std::pair<std::string, intptr_t> >& words, intptr_t current,
            Typesetter::Alignment alignment = Typesetter::AlignLeft)
        {
            Typesetter::Ptr typesetter = Typesetter::create (width, StripHeight);
            typesetter->setSectionAlignment (alignment);
            Typesetter::Style* ink = typesetter->createStyle ("", Ink);
            Typesetter::Style* red = typesetter->createStyle ("", Red);
            Typesetter::Style* faded = typesetter->createStyle ("", Faded);
            bool first = true;
            for (const auto& word : words)
            {
                if (!first)
                    typesetter->write (faded, span ("   "));
                first = false;
                if (word.second == 0)
                    typesetter->write (faded, span (word.first));
                else if (word.second == current)
                    typesetter->write (red, span (word.first));
                else
                    typesetter->write (link (typesetter, ink, word.second), span (word.first));
            }
            return typesetter->complete();
        }

        void showStrips ()
        {
            const bool quests = mView == View_Quests;

            if (quests)
            {
                std::vector<std::pair<std::string, intptr_t> > tabs;
                for (int tab = 0; tab < Tab_Count; ++tab)
                    tabs.emplace_back (std::string (TabNames[tab]) + " " + std::to_string (countTab (Tab (tab))), Link_Tab + tab);
                page (TabsStrip)->showPage (wordStrip (PageWidth, tabs, Link_Tab + mTab), 0);

                std::vector<std::pair<std::string, intptr_t> > options;
                options.emplace_back (mSortAZ ? "Sorted A to Z" : "Sorted newest first", Link_Sort);
                if (!starters().empty() || !mStarterFilter.empty())
                    options.emplace_back ("Started by: " + (mStarterFilter.empty() ? std::string ("anyone") : mStarterFilter), Link_Starter);
                page (OptionsStrip)->showPage (wordStrip (PageWidth, options, -1), 0);
            }
            else
            {
                page (TabsStrip)->showPage (Book(), 0);
                page (OptionsStrip)->showPage (Book(), 0);
            }

            std::vector<std::pair<std::string, intptr_t> > views;
            for (int view = 0; view < View_Count; ++view)
                views.emplace_back (ViewNames[view], Link_View + view);
            page (ViewsStrip)->showPage (wordStrip (220, views, Link_View + mView), 0);

            show (TabsStrip, quests);
            show (OptionsStrip, quests);
            show (SearchEdit, quests);
            show (SearchLine, quests);
            updateSearchHint();
            show (IndexPage, mView != View_Diary);
            show (IndexNavStrip, mView != View_Diary);
            show (LeftBookPage, mView == View_Diary);
        }

        void updateSearchHint ()
        {
            MyGUI::EditBox* search = get<MyGUI::EditBox> (SearchEdit);
            const bool focused = MyGUI::InputManager::getInstance().getKeyFocusWidget() == search;
            show (SearchHint, mView == View_Quests && !focused && search->getCaption().empty());
        }

        void buildQuestIndex ()
        {
            pickRows();

            Typesetter::Ptr typesetter = Typesetter::create (PageWidth, IndexHeight);
            Typesetter::Style* ink = typesetter->createStyle ("", Ink);
            Typesetter::Style* red = typesetter->createStyle ("", Red);
            Typesetter::Style* faded = typesetter->createStyle ("", Faded);

            if (mShown.empty())
            {
                std::string why;
                if (!mSearch.empty())
                    why = "No quest here has \"" + mSearch + "\" in its name.";
                else if (!mStarterFilter.empty())
                    why = "Nothing here was started by " + mStarterFilter + ".";
                else if (mTab == Tab_Shared)
                    why = "No quest of yours is shared with anyone yet. Quests you pick up while travelling in a company are shared with it.";
                else if (mTab == Tab_Finished)
                    why = "Nothing finished yet.";
                else
                    why = "No quests yet. Go and find some trouble.";
                typesetter->write (faded, span (why));
            }

            const bool sections = !mSortAZ;
            bool anyNew = false;
            for (size_t index : mShown)
                anyNew = anyNew || mRows[index].mNewWhenOpened;

            int section = -1;   // 0 = new, 1 = the rest, 2 = finished (All tab)
            for (size_t i = 0; i < mShown.size(); ++i)
            {
                const Row& row = mRows[mShown[i]];

                if (sections)
                {
                    const int wanted = row.mNewWhenOpened ? 0 : (mTab == Tab_All && row.mFinished) ? 2 : 1;
                    if (wanted != section && (anyNew || mTab == Tab_All))
                    {
                        if (section != -1)
                            typesetter->sectionBreak (8);
                        const char* title = wanted == 0 ? "New since you last looked"
                            : wanted == 2 ? "Finished" : mTab == Tab_Finished ? "Finished" : mTab == Tab_Shared ? "Shared" : "Active";
                        typesetter->write (red, span (title));
                        typesetter->sectionBreak (0);   // every row its own section, so pages break between rows
                    }
                    section = wanted;
                }

                if (row.mNew)
                    typesetter->write (red, span ("* "));
                if (row.mKey == mSelected)
                    typesetter->write (red, span (row.mName));
                else
                    typesetter->write (link (typesetter, ink, Link_Row + i, row.mFinished && mTab != Tab_Finished), span (row.mName));
                if (!row.mShared.empty())
                    typesetter->write (faded, span ("  with " + row.mShared));
                typesetter->sectionBreak (0);   // every row its own section, so pages break between rows
            }

            mIndexBook = typesetter->complete();
        }

        void gatherTopics ()
        {
            mTopics.clear();
            mLetters.clear();
            const MWBase::Journal* journal = MWBase::Environment::get().getJournal();
            std::set<Utf8Stream::UnicodeChar> letters;
            for (MWBase::Journal::TTopicIter i = journal->topicBegin(); i != journal->topicEnd(); ++i)
            {
                TopicRow topic;
                topic.mName = i->second.getName();
                if (topic.mName.empty())
                    continue;
                topic.mId = intptr_t (&i->second);
                Utf8Stream stream (topic.mName.c_str());
                topic.mLetter = Misc::StringUtils::toLowerUtf8 (stream.peek());
                letters.insert (topic.mLetter);
                mTopics.push_back (topic);
            }
            std::sort (mTopics.begin(), mTopics.end(), [] (const TopicRow& left, const TopicRow& right)
            {
                return Misc::StringUtils::lowerCase (left.mName) < Misc::StringUtils::lowerCase (right.mName);
            });
            mLetters.assign (letters.begin(), letters.end());
            if (std::find (mLetters.begin(), mLetters.end(), mLetter) == mLetters.end())
                mLetter = mLetters.empty() ? 0 : mLetters.front();
        }

        static std::string letterText (Utf8Stream::UnicodeChar letter)
        {
            // upper case for display; only plain a-z needs doing by hand
            if (letter >= 'a' && letter <= 'z')
                letter = letter - 'a' + 'A';
            std::string text;
            if (letter < 0x80)
                text += static_cast<char> (letter);
            else if (letter < 0x800)
            {
                text += static_cast<char> (0xC0 | (letter >> 6));
                text += static_cast<char> (0x80 | (letter & 0x3F));
            }
            else
            {
                text += static_cast<char> (0xE0 | (letter >> 12));
                text += static_cast<char> (0x80 | ((letter >> 6) & 0x3F));
                text += static_cast<char> (0x80 | (letter & 0x3F));
            }
            return text;
        }

        void buildTopicIndex ()
        {
            Typesetter::Ptr typesetter = Typesetter::create (PageWidth, IndexHeight);
            Typesetter::Style* ink = typesetter->createStyle ("", Ink);
            Typesetter::Style* red = typesetter->createStyle ("", Red);
            Typesetter::Style* faded = typesetter->createStyle ("", Faded);

            mShownTopics.clear();
            if (mTopics.empty())
            {
                typesetter->write (faded, span ("You have heard of no topics yet. Talk to people."));
                mIndexBook = typesetter->complete();
                return;
            }

            for (size_t i = 0; i < mLetters.size(); ++i)
            {
                const std::string text = letterText (mLetters[i]);
                if (mLetters[i] == mLetter)
                    typesetter->write (red, span (text));
                else
                    typesetter->write (link (typesetter, ink, Link_Letter + i), span (text));
                typesetter->write (faded, span ("  "));
            }
            typesetter->sectionBreak (8);

            for (size_t i = 0; i < mTopics.size(); ++i)
            {
                if (mTopics[i].mLetter != mLetter)
                    continue;
                typesetter->write (link (typesetter, ink, Link_Row + mShownTopics.size()), span (mTopics[i].mName));
                typesetter->sectionBreak (0);
                mShownTopics.push_back (i);
            }

            mIndexBook = typesetter->complete();
        }

        void showIndex ()
        {
            if (mView == View_Diary)
                return;

            const size_t pages = mIndexBook ? mIndexBook->pageCount() : 0;
            if (mIndexPage >= pages)
                mIndexPage = pages ? pages - 1 : 0;
            page (IndexPage)->showPage (pages ? mIndexBook : Book(), mIndexPage);

            std::vector<std::pair<std::string, intptr_t> > nav;
            if (pages > 1)
            {
                nav.emplace_back ("<", mIndexPage > 0 ? intptr_t (Link_IndexPrev) : 0);
                nav.emplace_back (std::to_string (mIndexPage + 1) + " of " + std::to_string (pages), 0);
                nav.emplace_back (">", mIndexPage + 1 < pages ? intptr_t (Link_IndexNext) : 0);
            }
            page (IndexNavStrip)->showPage (nav.empty() ? Book() : wordStrip (140, nav, -1, Typesetter::AlignRight), 0);
        }

        void rebuildIndex (bool keepPage = false)
        {
            if (mView == View_Quests)
                buildQuestIndex();
            else if (mView == View_Topics)
                buildTopicIndex();
            if (!keepPage)
                mIndexPage = 0;
            showStrips();
            showIndex();
        }

        /// turn the index to the page the picked quest is on
        void bringSelectedIntoView ()
        {
            // rows fill the pages evenly enough that the row's share of the list finds its page; step on if it is not
            // there (the typesetter does not say which page a line landed on)
            if (!mIndexBook || mIndexBook->pageCount() < 2)
                return;
            for (size_t i = 0; i < mShown.size(); ++i)
            {
                if (mRows[mShown[i]].mKey == mSelected)
                {
                    mIndexPage = std::min (mIndexBook->pageCount() - 1, i * mIndexBook->pageCount() / mShown.size());
                    return;
                }
            }
        }

        // ---------------------------------------------------------------------------------------------------------
        // The right page
        // ---------------------------------------------------------------------------------------------------------

        Book questBook (const Row& row)
        {
            std::vector<std::string> notes;
            std::string line;
            if (row.mFinished)
                line = "Finished";
            if (!row.mStarter.empty())
                line += std::string (line.empty() ? "S" : ". S") + "tarted by " + row.mStarter;
            if (!row.mShared.empty())
                line += std::string (line.empty() ? "S" : ". S") + "hared with " + row.mShared;
            if (!line.empty())
                notes.push_back (line + ".");

            if (row.mServer)
                return createTextBook (row.mName, notes, row.mText.empty() ? std::string ("Nothing written down for this one.") : row.mText);
            return createQuestBookNewestFirst (row.mName, notes);
        }

        void selectRow (size_t rowIndex, bool sound = true)
        {
            Row& row = mRows[rowIndex];
            mSelected = row.mKey;
            mBackBook.reset();
            mRightBook = questBook (row);
            mRightPage = 0;

            if (row.mNew || mSeen.find (row.mKey) == mSeen.end() || mSeen[row.mKey] != row.mStamp)
            {
                row.mNew = false;
                mSeen[row.mKey] = row.mStamp;
                saveSeen();
            }

            if (sound)
                MWBase::Environment::get().getWindowManager()->playSound ("book page");
        }

        void showBooks ()
        {
            size_t pages = 0;
            size_t current = 0;

            if (mView == View_Diary)
            {
                pages = mDiaryBook ? mDiaryBook->pageCount() : 0;
                current = mDiaryPage;
                page (LeftBookPage)->showPage (current < pages ? mDiaryBook : Book(), current);
                page (RightBookPage)->showPage (current + 1 < pages ? mDiaryBook : Book(), current + 1);
                show (PrevPageBTN, current >= 2);
                show (NextPageBTN, current + 2 < pages);
                get<MyGUI::TextBox> (PageNum)->setCaption (pages <= 2 ? std::string()
                    : current + 2 <= pages ? std::to_string (current + 1) + " - " + std::to_string (current + 2) + " of " + std::to_string (pages)
                    : std::to_string (current + 1) + " of " + std::to_string (pages));
            }
            else
            {
                pages = mRightBook ? mRightBook->pageCount() : 0;
                current = mRightPage;
                page (RightBookPage)->showPage (current < pages ? mRightBook : Book(), current);
                show (PrevPageBTN, current >= 1);
                show (NextPageBTN, current + 1 < pages);
                get<MyGUI::TextBox> (PageNum)->setCaption (pages > 1
                    ? std::to_string (current + 1) + " of " + std::to_string (pages) : "");
            }

            const bool back = mView != View_Diary && mBackBook;
            show (JournalBTN, back);
            show (CloseBTN, !back);
        }

        // ---------------------------------------------------------------------------------------------------------
        // Opening, closing, keeping up
        // ---------------------------------------------------------------------------------------------------------

        void refresh (bool reselect)
        {
            gatherRows();

            if (mView == View_Topics)
                gatherTopics();

            if (mView == View_Diary)
            {
                mDiaryBook = mModel->isEmpty() ? createEmptyJournalBook() : createJournalBook();
                const size_t pages = mDiaryBook->pageCount();
                mDiaryPage = pages ? pages - 1 : 0;
                if (mDiaryPage % 2)
                    --mDiaryPage;
            }

            rebuildIndex();

            if (mView == View_Quests && reselect)
            {
                Row* row = selectedRow();
                if (!row || std::find_if (mShown.begin(), mShown.end(), [&] (size_t i) { return &mRows[i] == row; }) == mShown.end())
                {
                    mSelected.clear();
                    mRightBook.reset();
                    if (!mShown.empty())
                        selectRow (mShown.front(), false);
                }
                else
                    selectRow (row - &mRows[0], false);
                bringSelectedIntoView();
                rebuildIndex (true);
            }

            showBooks();
        }

        void onOpen () override
        {
            if (!MWBase::Environment::get().getWindowManager()->getJournalAllowed())
                MWBase::Environment::get().getWindowManager()->popGuiMode();

            mModel->load();
            mOpen = true;

            mwmp::JournalPlus::setBookOpen (true);

            // every opening starts on what is going on now, with nothing filtered away
            mView = View_Quests;
            mTab = Tab_Active;
            mStarterFilter.clear();
            mStickyNew.clear();

            loadSeen();
            get<MyGUI::EditBox> (SearchEdit)->setCaption ("");
            mSearch.clear();
            mBackBook.reset();
            refresh (true);

            // news first: the book opens on the newest thing that changed since it was last looked at
            for (size_t index : mShown)
            {
                if (mRows[index].mNewWhenOpened)
                {
                    selectRow (index, false);
                    mIndexPage = 0;
                    rebuildIndex (true);
                    showBooks();
                    break;
                }
            }

            MWBase::Environment::get().getWindowManager()->setKeyFocusWidget (get<MyGUI::Widget> (CloseBTN));
        }

        void onClose () override
        {
            mOpen = false;
            mwmp::JournalPlus::setBookOpen (false);
            mModel->unload();

            for (const char* name : { TabsStrip, OptionsStrip, ViewsStrip, IndexNavStrip, IndexPage, LeftBookPage, RightBookPage })
                page (name)->showPage (Book(), 0);
            mIndexBook.reset();
            mRightBook.reset();
            mBackBook.reset();
            mDiaryBook.reset();
            mTopics.clear();
            mShownTopics.clear();
        }

        void onFrame (float duration) override
        {
            if (!mOpen)
                return;

            // keep the keyboard on the book: a click on a page leaves it with nothing, and the arrow keys would go dead
            MyGUI::Widget* focus = MyGUI::InputManager::getInstance().getKeyFocusWidget();
            if (focus != get<MyGUI::Widget> (SearchEdit) && focus != get<MyGUI::Widget> (CloseBTN)
                && focus != get<MyGUI::Widget> (JournalBTN) && focus != get<MyGUI::Widget> (PrevPageBTN)
                && focus != get<MyGUI::Widget> (NextPageBTN))
                MWBase::Environment::get().getWindowManager()->setKeyFocusWidget (get<MyGUI::Widget> (CloseBTN));
            // the server sent news about quests, or the journal grew, while the book is open
            const MWBase::Journal* journal = MWBase::Environment::get().getJournal();
            const size_t size = std::distance (journal->begin(), journal->end());
            if (mRevision != mwmp::JournalPlus::getRevision() || size != mJournalSize)
                refresh (mView == View_Quests && !mBackBook);
        }

        void setView (View view)
        {
            if (view == mView)
                return;
            mView = view;
            mBackBook.reset();
            mRightBook.reset();
            mRightPage = 0;
            refresh (true);
            MWBase::Environment::get().getWindowManager()->playSound ("book page");
        }

        // ---------------------------------------------------------------------------------------------------------
        // Clicks and keys
        // ---------------------------------------------------------------------------------------------------------

        void notifyStripLink (MWGui::TypesetBook::InteractiveId id)
        {
            if (id >= Link_Tab && id < Link_Tab + Tab_Count)
            {
                mTab = Tab (id - Link_Tab);
                mStickyNew.clear();
                for (Row& row : mRows)
                    row.mNewWhenOpened = row.mNew;
                refresh (true);
                MWBase::Environment::get().getWindowManager()->playSound ("book page");
            }
            else if (id == Link_Sort)
            {
                mSortAZ = !mSortAZ;
                saveSeen();
                rebuildIndex();
            }
            else if (id == Link_Starter)
            {
                // anyone -> each player who started something -> anyone
                const std::vector<std::string> names = starters();
                auto found = std::find (names.begin(), names.end(), mStarterFilter);
                if (mStarterFilter.empty())
                    mStarterFilter = names.empty() ? std::string() : names.front();
                else if (found == names.end() || found + 1 == names.end())
                    mStarterFilter.clear();
                else
                    mStarterFilter = *(found + 1);
                refresh (true);
            }
            else if (id >= Link_View && id < Link_View + View_Count)
                setView (View (id - Link_View));
            else if (id == Link_IndexPrev || id == Link_IndexNext)
                turnIndex (id == Link_IndexNext ? 1 : -1);
        }

        void turnIndex (int by)
        {
            if (!mIndexBook)
                return;
            const size_t pages = mIndexBook->pageCount();
            if ((by < 0 && mIndexPage == 0) || (by > 0 && mIndexPage + 1 >= pages))
                return;
            mIndexPage += by;
            showIndex();
            MWBase::Environment::get().getWindowManager()->playSound ("book page");
        }

        void notifyIndexLink (MWGui::TypesetBook::InteractiveId id)
        {
            if (mView == View_Quests)
            {
                const size_t shown = id - Link_Row;
                if (id < Link_Row || shown >= mShown.size())
                    return;
                selectRow (mShown[shown]);
                rebuildIndex (true);
                showBooks();
            }
            else if (mView == View_Topics)
            {
                if (id >= Link_Letter)
                {
                    const size_t letter = id - Link_Letter;
                    if (letter < mLetters.size())
                    {
                        mLetter = mLetters[letter];
                        rebuildIndex();
                        MWBase::Environment::get().getWindowManager()->playSound ("book page");
                    }
                }
                else if (id >= Link_Row && size_t (id - Link_Row) < mShownTopics.size())
                {
                    mBackBook.reset();
                    mRightBook = createTopicBook (uintptr_t (mTopics[mShownTopics[id - Link_Row]].mId));
                    mRightPage = 0;
                    showBooks();
                    MWBase::Environment::get().getWindowManager()->playSound ("book page");
                }
            }
        }

        /// a blue word in an entry: that topic, on the right page; the "journal" button comes back
        void notifyTopicLink (MWGui::TypesetBook::InteractiveId id)
        {
            if (mView == View_Diary)
            {
                // leave the diary where it is and read the topic in the topics view
                mView = View_Topics;
                gatherTopics();
                rebuildIndex();
                mBackBook.reset();
            }
            else if (mView == View_Quests && !mBackBook && mRightBook)
            {
                mBackBook = mRightBook;
                mBackPage = mRightPage;
            }
            mRightBook = createTopicBook (uintptr_t (id));
            mRightPage = 0;
            showBooks();
            MWBase::Environment::get().getWindowManager()->playSound ("book page");
        }

        void notifyBack (MyGUI::Widget* sender)
        {
            if (!mBackBook)
                return;
            mRightBook = mBackBook;
            mRightPage = mBackPage;
            mBackBook.reset();
            showBooks();
            MWBase::Environment::get().getWindowManager()->playSound ("book page");
            MWBase::Environment::get().getWindowManager()->setKeyFocusWidget (get<MyGUI::Widget> (CloseBTN));
        }

        void turnBook (int by)
        {
            if (mView == View_Diary)
            {
                const size_t pages = mDiaryBook ? mDiaryBook->pageCount() : 0;
                if ((by < 0 && mDiaryPage < 2) || (by > 0 && mDiaryPage + 2 >= pages))
                    return;
                mDiaryPage += 2 * by;
            }
            else
            {
                const size_t pages = mRightBook ? mRightBook->pageCount() : 0;
                if ((by < 0 && mRightPage == 0) || (by > 0 && mRightPage + 1 >= pages))
                    return;
                mRightPage += by;
            }
            showBooks();
            MWBase::Environment::get().getWindowManager()->playSound ("book page");
        }

        void notifyPrevPage (MyGUI::Widget* sender) { turnBook (-1); refocus (sender); }
        void notifyNextPage (MyGUI::Widget* sender) { turnBook (1); refocus (sender); }

        /// a page button that just hid itself can't keep the keys
        void refocus (MyGUI::Widget* sender)
        {
            if (sender && !sender->getVisible())
                MWBase::Environment::get().getWindowManager()->setKeyFocusWidget (
                    get<MyGUI::Widget> (get<MyGUI::Widget> (CloseBTN)->getVisible() ? CloseBTN : JournalBTN));
        }

        void notifyBookWheel (MyGUI::Widget* sender, int rel) { turnBook (rel < 0 ? 1 : -1); }
        void notifyIndexWheel (MyGUI::Widget* sender, int rel) { turnIndex (rel < 0 ? 1 : -1); }

        /// up and down step through the index, left and right turn the pages
        void notifyKeyPress (MyGUI::Widget* sender, MyGUI::KeyCode key, MyGUI::Char character)
        {
            if (key == MyGUI::KeyCode::ArrowLeft)
                turnBook (-1);
            else if (key == MyGUI::KeyCode::ArrowRight)
                turnBook (1);
            else if ((key == MyGUI::KeyCode::ArrowUp || key == MyGUI::KeyCode::ArrowDown) && mView == View_Quests && !mShown.empty())
            {
                size_t at = 0;
                bool found = false;
                for (size_t i = 0; i < mShown.size(); ++i)
                {
                    if (mRows[mShown[i]].mKey == mSelected)
                    {
                        at = i;
                        found = true;
                    }
                }
                if (found && key == MyGUI::KeyCode::ArrowUp && at > 0)
                    --at;
                else if (found && key == MyGUI::KeyCode::ArrowDown && at + 1 < mShown.size())
                    ++at;
                else if (found)
                    return;
                selectRow (mShown[at]);
                bringSelectedIntoView();
                rebuildIndex (true);
                showBooks();
            }
            else if ((key == MyGUI::KeyCode::ArrowUp || key == MyGUI::KeyCode::ArrowDown) && mView == View_Diary)
                turnBook (key == MyGUI::KeyCode::ArrowDown ? 1 : -1);
        }

        void notifySearchChanged (MyGUI::EditBox* sender)
        {
            mSearch = Misc::StringUtils::lowerCase (std::string (sender->getCaption()));
            rebuildIndex();
        }

        void notifySearchFocus (MyGUI::Widget* sender, MyGUI::Widget* other)
        {
            updateSearchHint();
        }

        /// Enter in the search line opens the first quest found
        void notifySearchAccept (MyGUI::EditBox* sender)
        {
            if (mShown.empty())
                return;
            selectRow (mShown.front());
            rebuildIndex (true);
            showBooks();
            MWBase::Environment::get().getWindowManager()->setKeyFocusWidget (get<MyGUI::Widget> (CloseBTN));
        }

        void notifyClose (MyGUI::Widget* sender)
        {
            MWBase::WindowManager* windowManager = MWBase::Environment::get().getWindowManager();
            windowManager->playSound ("book close");
            windowManager->popGuiMode();
        }
    };
}

MWGui::JournalPlusWindow* MWGui::JournalPlusWindow::create (JournalViewModel::Ptr model, ToUTF8::FromType encoding,
    const std::string& userDataPath)
{
    return new JournalPlusImpl (model, encoding, userDataPath);
}

MWGui::JournalPlusWindow::JournalPlusWindow()
    : BookWindowBase("openmw_journal_plus.layout")
{
}
