#include "JournalPlus.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>

#include <components/misc/stringops.hpp>

namespace
{
    bool enabled = false;
    unsigned int revision = 0;
    std::map<std::string, mwmp::JournalPlus::QuestNote> notes;
    std::vector<mwmp::JournalPlus::ServerQuest> serverQuests;

    // "mm journal begin" ... "mm journal end": a whole new set, gathered aside and swapped in at once, so the open book
    // never shows half of it
    bool staging = false;
    std::map<std::string, mwmp::JournalPlus::QuestNote> stagedNotes;
    std::vector<mwmp::JournalPlus::ServerQuest> stagedQuests;

    bool refreshWanted = false;
    std::chrono::steady_clock::time_point lastRefresh;
    bool refreshedOnce = false;

    std::vector<std::string> splitOn(const std::string& text, char separator)
    {
        std::vector<std::string> out;
        std::string::size_type start = 0;
        while (true)
        {
            std::string::size_type end = text.find(separator, start);
            out.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
        return out;
    }

    std::string trim(const std::string& text)
    {
        std::string::size_type first = text.find_first_not_of(" \t");
        if (first == std::string::npos)
            return "";
        std::string::size_type last = text.find_last_not_of(" \t");
        return text.substr(first, last - first + 1);
    }
}

namespace mwmp
{
    namespace JournalPlus
    {
        bool isEnabled()
        {
            return enabled;
        }

        static bool sBookOpen = false;
        void setBookOpen(bool open)
        {
            if (open && !sBookOpen && enabled)
                refreshWanted = true;
            sBookOpen = open;
        }

        bool takeRefreshRequest()
        {
            if (!refreshWanted)
                return false;
            refreshWanted = false;
            const auto now = std::chrono::steady_clock::now();
            if (refreshedOnce && now - lastRefresh < std::chrono::seconds(3))
                return false;
            refreshedOnce = true;
            lastRefresh = now;
            return true;
        }
        bool isBookOpen() { return sBookOpen; }

        unsigned int getRevision()
        {
            return revision;
        }

        const QuestNote* findNote(const std::string& topicId)
        {
            auto found = notes.find(Misc::StringUtils::lowerCase(topicId));
            return found == notes.end() ? nullptr : &found->second;
        }

        const std::vector<ServerQuest>& getServerQuests()
        {
            return serverQuests;
        }

        void handle(const std::string& what, const std::string& rest)
        {
            if (what == "begin")
            {
                staging = true;
                stagedNotes.clear();
                stagedQuests.clear();
                return;
            }
            if (what == "end")
            {
                if (staging)
                {
                    notes.swap(stagedNotes);
                    serverQuests.swap(stagedQuests);
                    stagedNotes.clear();
                    stagedQuests.clear();
                    staging = false;
                    ++revision;
                }
                return;
            }

            std::map<std::string, QuestNote>& notes = staging ? stagedNotes : ::notes;
            std::vector<ServerQuest>& serverQuests = staging ? stagedQuests : ::serverQuests;
            if (!staging)
                ++revision;

            if (what == "on" || what == "off")
            {
                enabled = what == "on";   // the window manager asks isEnabled() each time the journal opens
            }
            else if (what == "clear")
            {
                notes.clear();
                serverQuests.clear();
            }
            else if (what == "q")
            {
                for (const std::string& record : splitOn(rest, ';'))
                {
                    std::vector<std::string> fields = splitOn(record, '|');
                    std::string topic = Misc::StringUtils::lowerCase(trim(fields[0]));
                    if (topic.empty())
                        continue;
                    QuestNote note;
                    if (fields.size() > 1)
                        note.starter = trim(fields[1]);
                    if (fields.size() > 2)
                        note.shared = trim(fields[2]);
                    notes[topic] = note;
                }
            }
            else if (what == "s")
            {
                std::vector<std::string> fields = splitOn(rest, '|');
                if (fields.size() < 3 || trim(fields[0]).empty())
                    return;
                ServerQuest quest;
                quest.id = trim(fields[0]);
                quest.finished = trim(fields[1]) == "f";
                quest.name = trim(fields[2]);
                if (fields.size() > 3)
                    quest.starter = trim(fields[3]);
                if (fields.size() > 4)
                    quest.shared = trim(fields[4]);
                if (fields.size() > 5)
                {
                    quest.text = trim(fields[5]);
                    for (char& c : quest.text)
                        if (c == '^')
                            c = '\n';
                }
                for (ServerQuest& have : serverQuests)
                {
                    if (have.id == quest.id)
                    {
                        have = quest;
                        return;
                    }
                }
                serverQuests.push_back(quest);
            }
            else if (what == "drop")
            {
                const std::string id = trim(rest);
                for (auto it = serverQuests.begin(); it != serverQuests.end(); ++it)
                {
                    if (it->id == id)
                    {
                        serverQuests.erase(it);
                        break;
                    }
                }
            }
        }

        void reset()
        {
            notes.clear();
            serverQuests.clear();
            stagedNotes.clear();
            stagedQuests.clear();
            staging = false;
            refreshWanted = false;
            refreshedOnce = false;
            ++revision;
            enabled = false;
        }
    }
}
