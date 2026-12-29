#ifndef MWGUI_JOURNALBOOKS_HPP
#define MWGUI_JOURNALBOOKS_HPP

#include "bookpage.hpp"
#include "journalviewmodel.hpp"

#include <components/to_utf8/to_utf8.hpp>

#include <string>
#include <vector>

namespace MWGui
{
    MWGui::BookTypesetter::Utf8Span to_utf8_span (char const * text);

    struct JournalBooks
    {
        typedef TypesetBook::Ptr Book;
        JournalViewModel::Ptr mModel;

        JournalBooks (JournalViewModel::Ptr model, ToUTF8::FromType encoding);

        Book createEmptyJournalBook ();
        Book createJournalBook ();
        Book createTopicBook (uintptr_t topicId);
        Book createTopicBook (const std::string& topicId);
        Book createQuestBook (const std::string& questName);
        Book createTopicIndexBook ();

        /// (custom client) page size for the books made from here on (the stock journal's is 240 x 320)
        void setPageSize (int width, int height);
        /// (custom client) one quest: its name, a few note lines (who started it, who shares it), then its
        /// entries with their dates, newest first
        Book createQuestBookNewestFirst (const std::string& questName, const std::vector<std::string>& notes);
        /// (custom client) a page of plain text under a name and note lines (a server quest)
        Book createTextBook (const std::string& title, const std::vector<std::string>& notes, const std::string& text);

        ToUTF8::FromType mEncoding;
        int mIndexPagesCount;
        int mPageWidth;
        int mPageHeight;

    private:
        BookTypesetter::Ptr createTypesetter ();
        BookTypesetter::Ptr createLatinJournalIndex ();
        BookTypesetter::Ptr createCyrillicJournalIndex ();
    };
}

#endif // MWGUI_JOURNALBOOKS_HPP
