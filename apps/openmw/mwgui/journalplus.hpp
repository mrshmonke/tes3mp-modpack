#ifndef MWGUI_JOURNALPLUS_H
#define MWGUI_JOURNALPLUS_H

#include "windowbase.hpp"

#include <components/to_utf8/to_utf8.hpp>

#include <memory>
#include <string>

namespace MWGui
{
    struct JournalViewModel;

    /// The better journal of the custom client: the same book, with a quest index on the left page and one quest on
    /// the right. The window manager opens it in place of the stock journal while the server has it switched on
    /// (mm journal on, see apps/openmw/mwmp/JournalPlus.hpp).
    struct JournalPlusWindow : public BookWindowBase
    {
        JournalPlusWindow();

        /// userDataPath: where "new since you last looked" is remembered, one small file per character
        static JournalPlusWindow* create (std::shared_ptr <JournalViewModel> model, ToUTF8::FromType encoding,
            const std::string& userDataPath);

        virtual ~JournalPlusWindow () {}
    };
}

#endif
