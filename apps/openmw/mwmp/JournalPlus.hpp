#ifndef OPENMW_MWMP_JOURNALPLUS_HPP
#define OPENMW_MWMP_JOURNALPLUS_HPP

/*
    The better journal (custom client): what the server tells the journal book.

    The book itself (apps/openmw/mwgui/journalplus.cpp) reads the player's own journal as always. The server adds
    what only it knows, with console commands (see CustomClient.hpp):

      mm journal on|off                 use the new journal book (off = the stock one). Off by default.
      mm journal clear                  forget everything below (sent before a full resend)
      mm journal q <topic id>|<starter>|<shared with, comma separated>[;<topic id>|...]
                                        who started a Morrowind quest (by its journal topic id) and who in the
                                        company has it too. Several quests fit on one line, separated by ";"
      mm journal s <id>|<a or f>|<name>|<starter>|<shared with>|<text>
                                        a server quest (one the game's own journal knows nothing about): a = active,
                                        f = finished; text = what to do now, "^" starts a new line
      mm journal drop <id>              that server quest is gone
      mm journal begin ... end          everything between is a whole new set (as after clear), swapped in at once
                                        at "end" so the open book never shows half of it

    Each time the book opens (at most every 3 seconds, and only after "mm journal on") the client sends the chat
    command /mmjournal, the server's cue to send the set again if it changed.

    Names and text may contain spaces; "|" and ";" may not appear inside a field.
*/

#include <map>
#include <string>
#include <vector>

namespace mwmp
{
    namespace JournalPlus
    {
        struct QuestNote
        {
            std::string starter;   // empty = unknown (from before the server kept track)
            std::string shared;    // "Leemon, Alex", empty = nobody else
        };

        struct ServerQuest
        {
            std::string id;
            std::string name;
            bool finished = false;
            std::string starter;
            std::string shared;
            std::string text;      // lines separated by '\n'
        };

        bool isEnabled();
        /// A change counter: the open journal rebuilds its index when this moves
        unsigned int getRevision();

        /// the book is open on screen (the chat window steps aside for it)
        void setBookOpen(bool open);
        bool isBookOpen();

        /// true once after the book opens (at most every 3 seconds): time to ask the server for fresh quest notes
        bool takeRefreshRequest();

        /// Note for a Morrowind quest's journal topic (lower-case id), or nullptr
        const QuestNote* findNote(const std::string& topicId);
        const std::vector<ServerQuest>& getServerQuests();

        /// "mm journal ..." with the words after "journal" (rest = the raw text after the sub-verb)
        void handle(const std::string& what, const std::string& rest);
        void reset();
    }
}

#endif
