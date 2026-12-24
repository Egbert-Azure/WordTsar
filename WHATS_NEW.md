# What's New

Release history for WordTsar, in reverse chronological order.

## 0.22.0 (2026-12-23) Paragraph styles and upstream 0.5.1926

**Fixes**

- Fixed: saving a WordStar 5, 6 or 7 file lost its paragraph styles and its style library. Both apps now keep them and write them back unchanged, also after editing, undo and crash recovery. WordTsar does not show, apply or edit styles. A save as text, RTF or Word leaves them out, and the warning before such a save names them. A block pasted in WordTsar.app or appended with ^KW keeps its styles only if the other document has the same style library.
- Fixed: line breaks in a Word file were dropped, so the words around them ran together. Text before or after a page break in the same paragraph no longer runs into the .pa line. A line that starts with a dot after a line break stays text and does not become a dot command.
- Fixed: non-breaking hyphens, optional hyphens and characters from Insert > Symbol in a Word file were dropped. A character of a font such as Wingdings keeps that font.
- Fixed: a Word file with a style based on itself or on a missing style, or with a table cell spanning a huge number of columns, hung WordTsar.
- Fixed: in an RTF file, a paragraph that starts with an umlaut, a quote, a tab, a field or another escaped character was joined to the paragraph before it.
- Fixed: in an RTF file, the character after a Unicode character was lost when the file gives no replacement character for it (\uc0), and further replacement characters showed as text.
- Fixed: a byte FF in an RTF file ended it, and the rest of the text was not loaded.
- Fixed: a document saved as RTF had a blank line after every paragraph when it was opened again.
- Fixed: a line break in an RTF header or footer was dropped, so its words ran together, and one at the start of a paragraph was lost.
- Fixed: in a centered or right-aligned RTF header or footer that starts with an umlaut, a quote or a page number, that character stood before the center or right tab.
- Fixed: an RTF file cut off in the middle of the text lost its last letter, and one cut off in a control word got an extra letter.
- Fixed: characters stored as plain 8-bit bytes in an RTF file were dropped. They are now read in the code page the file names.
- Fixed: non-breaking hyphens in an RTF file were dropped.
- Fixed: a zero byte in an RTF file ended it, and the rest of the text was not loaded.
- Fixed: pasting several lines in overwrite mode deleted one character of the current line for every pasted character. Only the first pasted line replaces text now; the other lines are inserted.
- Fixed: saving as RTF lost the text of .he and .fo lines and of the fifth header and footer line, and a header or footer got an empty line when the file was opened again.
- Fixed: a comment line (.. or .ig) saved as RTF came back as .<<< COMMENT >>> joined to the next line. It comes back as a .. line with its text and tabs. A brace or an umlaut in a comment no longer damages the RTF file.
- Fixed: a document that does not end in a line break got a space at its end when it was saved as RTF.
- Fixed: an emoji saved as RTF came back as another character. After a character made of several parts, such as a family emoji, a tab or a bold or italic code later in the paragraph could be lost.
- Fixed: a header or footer of several lines saved as RTF came back with its first lines repeated, and .h5 after .h2 came back as .h3. The lines keep their numbers now, and another dot line between them, such as .hm, no longer repeats them.
- Fixed: a left-aligned header or footer saved as RTF could come back centered.
- Fixed: a Word or RTF file with many thousands of nested elements or groups crashed WordTsar. RTF groups nested deeper than 1,000 are left out, and the message after opening names them.
- Fixed: in WordTsar.app, the & in a file or folder name was missing in the Recent Files menu.
- Fixed: inserting a file that cannot be read (^KR or Insert > File) said nothing. Both apps now show a message.
- Fixed: a damaged color, font or tab record in a WordStar file was left out without a word. The status line now says so when the file opens. The next save writes the file without the record.
- Fixed: Undo after inserting a file (^KR or Insert > File) removed other text, and Redo did not bring the file back. One Undo now removes exactly the inserted text, with its paragraph styles and the style library it brought into a document that had none, and Redo restores them. In both apps.
- The crash report of both apps says where to report the crash: https://github.com/Egbert-Azure/WordTsar/issues.
- Fixed: crash reports went to the current folder, so a crash of WordTsar.app started from the Finder left none. Both apps now write the ZIP and the stack trace to ~/Library/Logs/WordTsar, and the message names the file.
- Fixed: the notes typed after a crash of WordTsar.app were missing from the crash report and went into the next one. They now go only into the ZIP of their own report. The message of both apps also says that a file attached to a GitHub issue is public.
- Fixed: the ZIP of a crash report had no stack trace, although the message said so. It now contains the trace of this crash and no older one, in both apps.
- Fixed: Code Page in the System Preferences of ws took only the internal numbers 0 to 3, and 850 silently gave code page 437. It now shows and takes 437, 737, 850 and 1252, and a message refuses any other value. Saved settings stay as they are.

### Merged from upstream WordTsar 0.5.1926

**Additions**

- The dot command .uj works. .uj on and .uj dis (the default) spread the extra space of a justified line evenly between its words. .uj off adds only whole spaces, so a line can end up to one space before the right margin. WordTsar never adds space inside words.
- Soft space dots in Screen Settings: Always On, Always Off or with command tags. ws marks the soft spaces of every justified line, WordTsar.app those of lines justified with .uj off. Justified lines in ws now reach the right margin.
- Print in ws (^KP or File > Print) opens a dialog for the number of copies, a page range and Save as PDF. Enter prints the whole document once, as before. A PDF name such as ~/letter.pdf goes to the home folder, and ~ alone saves there under the document's name.

**Fixes**

- Fixed: OK in System Preferences moved an open document into the default folder in WordTsar.app, so the next save went there and could overwrite a file of the same name. The document now keeps its own folder; only an untitled document moves. In ws, OK in Preferences or System Preferences no longer stores the document's folder as the default folder.
- Fixed: a WordStar file or note ending in & or & and one more character lost them when it was opened.
- Fixed: a stray ESC in front of a formatting record in a WordStar file garbled or lost the text after it.
- Fixed: text was lost when a WordStar file had a header, color, font or tab record of an unusual size.
- Fixed: saving a WordStar file wrote random values into the width and previous font of a font that did not come from a WordStar file.
- Fixed: a dot command with thousands of nested brackets crashed WordTsar.app and ws. A value longer than 256 characters or nested deeper than 64 is now an error.
- Fixed: a malformed dot command value such as .mt 1..5, .po ((1 or .sr abc set a wrong value or 0. It is now an error and changes nothing.
- Fixed: a Word file with a very large list start number hung WordTsar. Start numbers above 32767 are read as 32767, and list letters past 780 as digits.
- Fixed: a note that a Word file refers to more than once was copied for every reference. It is now read once, at the first reference.
- Fixed: running out of memory, or another error in the reader, while a WordStar, RTF or Word file was opened or inserted ended the program. The file is now reported as too large or damaged.
- Fixed: replacing backwards through a document never ended when the replacement contained the search text. After a backward replacement the cursor is now at the start of the new text.
- Fixed: text pasted into ws by the terminal was read as keys, so a control character in it ran a command. It now goes in as text, as one undo step. Tabs and line breaks stay; other control characters are dropped. In a text field a paste is one line. While ^P, ^K or another command key waits, a paste only cancels it. The rest of a paste that arrives late is text too. If the terminal never sends the end of a paste, keys go in as text; pause a second, press Esc and pause again to get the commands back. This needs a terminal with bracketed paste, such as Terminal or iTerm2.
- Fixed: the page number variable &#& in the text printed the number of the last page on every page, in WordTsar.app and ws. Each page now prints its own number.
- Fixed: with .oj on, lines ended about 0.1 inch short of the right margin, each by a different amount. They now end at the margin, on screen and in print. Line and page breaks stay the same.
- Fixed: one Undo also removed the text typed before a cursor jump. Jumps such as ^QS, ^QD, ^QE, ^QX, ^QB and ^QK, Find, go to page or character, and a mouse click now start a new undo step.
- Fixed: in ws, Insert > Page Break in the middle of a line gave no page break: .pa was joined to the text before it, and in overwrite mode it replaced text. It now goes on a line of its own above the cursor's line, as in WordTsar.app.
- Fixed: in ws, the highlight of a found word stayed until the next search. A key, a mouse click or a paste now clears it.
- Fixed: in ws, ^W, ^Z and Ctrl+Page Up and Page Down did not scroll the screen by a line, and ^QE after a scroll with the wheel went to the wrong line.
- Fixed: in ws, the wheel and the scroll bar did not reach the end of a document with .ls 2 or a page break on the last screen, and a view scrolled sideways did not go all the way back.
- Fixed: ws ignored the arrows, Home, End, Page Up, Page Down and Delete with Shift, Ctrl or Option, and Shift+Tab. Ctrl+Left and Ctrl+Right now move by a word, Ctrl+Home and Ctrl+End go to the start and end of the document, and Shift+Tab goes back one field in a dialog. The terminal has to pass these keys on.
- Fixed: after an edit, a click, the selection and search highlights could be off by the number of characters typed in the paragraphs below that were not laid out again yet.
- Fixed: a blank line inserted above other blank lines could stop the page layout early, so the pages below stayed as they were.
- Fixed: the page break of a .cp was lost when the paragraph after it was edited.
- Fixed: a .pn that was edited into text or deleted kept its page number, and editing an earlier .pn could hide a later one, until the next full layout.
- Fixed: a paragraph whose .pm is at or right of the right margin did not wrap and ran off the page.
- Fixed: in a marked block, the text in front of a bold, font or other formatting code, a tab or a note marker was not highlighted, in WordTsar.app and ws.
- Fixed: moving or deleting by word, and word wrap, went to the wrong place in a paragraph after an emoji, a flag or a letter with a combining accent.
- Fixed: searching backwards missed a match directly before the cursor, and at the start of the document found the match at the cursor again.
- Fixed: File > Open in WordTsar.app and Ctrl+O in Modern mode, in both apps, did not go to the saved cursor position of the file.
- A save now also writes the folder to disk, so the saved file survives a power loss right after it.
- Fixed: in WordStar and RTF files, the font Bookman was saved as a font without a style, fonts such as Arial MT as math fonts, and fonts with din in the name, such as Dingbats, as sans serif.
- Fixed: a setting out of its range in the settings file, such as a font size of 0, a window of width 0 or an unknown code page, was used as it was. It is now corrected when the file is read. In ws, all but the code page are also corrected when System Preferences is closed with OK.
- Fixed: the auto-save interval in System Preferences had no effect in WordTsar.app, which always made its backup every 60 seconds. In both apps, 0 now turns off only the backup to NAME-bak.ws: the recovery file is still written every minute.
- Fixed: Print Preview in the File and View menus of WordTsar.app saved a changed document first. It now leaves the file alone, as ^OP does.
- Fixed: Page Down in WordTsar.app could move the old cursor line just above the window when the last line in the window was cut off. The old line now stays at the top, except where the step crosses a page break.
- Fixed: Replace of the entire or the rest of the file skipped a match directly after a replacement, and the count was too low.
- Fixed: a key such as an arrow, Enter, Tab or é, pressed while ^K, ^Q, ^O, ^P or ^M waited for its second key, did its normal work and the command kept waiting, so the next letter could delete a block. Such a key now cancels the command and does nothing else. Enter still completes ^P and ^O.
- Command tags (^OD) are on or off, as in WordStar 7, without the third state in between. With Dot Commands: Always On, dot commands stay on screen when the tags are off, also after a restart.
- Fixed: OK in System Preferences, and in ^OB of ws, set the command tags, help level and other screen settings back to what the settings file held. Both now start from the settings of the running program.
- Fixed: ^KV left the moved text unmarked. It now stays marked, so the block can be moved again, as in WordStar 7.
- ^KH protects the hidden block, as in WordStar 7: block commands and ^K] say "Hidden block. Press ^KH and try again." and change nothing. At help level 0 they work on the hidden block.
- Maintain Case in Find and Replace works, in WordTsar.app and ws: a word in capitals is replaced in capitals, one with a first capital with a first capital. WordTsar.app showed the option and ignored it, ws did not have it.
- F10 and ^K press OK in the ws dialogs, as in WordStar 7.
- Fixed: ^M\ left out the slash between the folder and the file name.
- Fixed: with a left margin (.lm) the ruler in WordTsar.app marked the cursor one left margin too far left, and command tags moved the mark. It now shows the printed position.
- Fixed: the ws ruler marked the cursor wrong on even pages with their own page offset (.poe), and the paragraph margin wrong with a left margin.
- Fixed: the ws spell check ignored the setting for dot commands and always checked them.
- In ws, ^QN and ^QO open the Spelling Check box with the suggestions. ^QN replaces the word; before, both only listed suggestions, and ^QN with the cursor on the first letter took the word before.
- Spell Check Global starts at the beginning of the document (^QR^QL), as in WordStar 7. It started at the cursor.
- Fixed: in ws dialogs long lines in lists and message texts ran over the border, and the cursor in a text field was in the wrong column after wide characters.
- In the ws file dialog, typing the name of a folder opens the folder. It was taken as the file to save.
- In ws, a message longer than the screen scrolls. The rest could not be read.
- Fixed: in ws, Escape with a drop-down list open cancelled the whole dialog. It now closes the list only. In System Preferences the arrow keys and Enter work in the open list.
- Fixed: a page size, margin or offset in Preferences that was empty or not a number was stored as 0. It now keeps the old value, in WordTsar.app and ws.
- Save Theme removes spaces around the name, in both apps. A blank name, or a built-in theme's name with spaces around it, is no longer saved.
- Fixed: a text color picked in ws was changed to the nearest color the terminal has. The document now gets the color as picked.
- Fixed: ws cut off fractions of a point, so text at 10.5 points was measured as 10, and subscript and superscript were too small. Lines and pages with such sizes can now break differently in ws, and match WordTsar.app.
- The cursor is no taller than its line with a small line height (.lh).
- Removed the Cancel button from the progress box of loading and inserting a file. It did nothing.
- Only the left mouse button runs the commands on the status bar.
- After a crash both apps end at once, without the normal clean-up, which could crash or hang again.
- After a crash WordTsar.app says that a crash report was created only when it was.
- Fixed: in ws, a wide character such as 世 or an emoji at the right edge of a box was drawn without its second half. A space is drawn there now.
- ws writes each screen update in one piece, so there is less flicker. Fixed: resizing the window while ws was drawing could leave parts of the screen undrawn.
- Fixed: in ws, a click past the end of a line put the cursor on the next line. It now goes to the end of the line.
- Fixed: in ws, the cursor could be out of sight after the window was made smaller.
- Fixed: in ws, Escape directly before an arrow key or a paste typed stray letters, and the pasted text could run commands. Alt with a digit lost the digit and the next key, the mouse reports of old terminals were typed as text, and a key could be cut in two while the window was resized.
- The PDF that ws makes for Print and Print Preview goes into a private folder of its own, so files of the same name no longer overwrite each other's. Print removes it once the printer has it, Print Preview when you quit the PDF viewer, and at the latest when ws ends. After a crash of ws it stays in the temporary folder.
- At the start ws asks the terminal how wide it draws joined emoji, such as a family, a skin tone or a flag, so they no longer run over the text next to them. A terminal that adds up the widths shows the first emoji only.
- ws runs on the terminal's alternate screen: when it ends, the shell's screen and its text are back. Fixed: after a crash in ws the mouse, the cursor shape and other terminal settings stayed changed.

**Known**

- In ws, a paste that contains the terminal's own end-of-paste code ends there. What follows is read as keys and can run commands.
- In ws, a paste in overwrite mode that stalls for more than a second can overwrite too much text.
- In ws, a paste that stalls inside a character such as an umlaut loses that character.
- An RTF file saved by an earlier version still opens with a blank line after every paragraph.
- When a document is saved as RTF, header lines repeat when body text sits between them.
- A paragraph in a Word file that starts with "." can become a dot command, also right after a page break.
- A Wingdings symbol from a Word file can be lost when the document is saved as WordStar.
- In a long document the page layout can stop early after edits.
- In ws, ^QX can stop short of the last visible line after ^Z.
- After lines are inserted above a .pn, the page number shown on the screen can stay the old one until the next full layout.
- After a crash of ws, the Print Preview PDF stays in the temporary folder.
- At help level 0, block commands still work on a hidden block.

## 0.21.1 (2026-12-16) Umlauts and input methods

**Additions**

- In WordTsar.app, WORDTSAR_KEYLOG=1 writes every key and input method event the editor gets to ~/Library/Logs/WordTsar/keys.log. Without the variable nothing is written.

**Fixes**

- Fixed: in WordTsar.app, input method text did not work. Press and hold on a, then picking ä, gave aä, and the accent menu opened at the middle of the window's top edge. Pending text such as the ¨ after Option+U, or the digits of Unicode Hex Input, now shows underlined at the caret and is not in the document; the accent menu opens at the caret; a picked accent replaces the letter; and each input method commit is one undo step. While text is pending, no key runs a command or is typed.
- Fixed: in WordTsar.app, an Option dead key that reaches the editor as a key with its accent (Option+U ¨, Option+E ´, Option+` `, Option+I ˆ, Option+N ˜) typed the bare accent. It is now held and combined with the next letter as macOS does: Option+U then a gives ä, Shift+A gives Ä, Option+E then e gives é. Space gives the accent itself, a letter that does not combine gives the accent and the letter, and a command key drops the accent. Option+Shift+U still types ¨.

## 0.21.0 (2026-12-11) Upstream merge

### Merged from upstream WordTsar 0.5.1893

This brings in the fixes and features from Gerald Brandt's WordTsar 0.5.1893, adapted to the macOS builds.

**Additions**

- Crash recovery. Every autosave also writes a recovery file for the document, untitled documents included. The files are in ~/Library/Application Support/WordTsar, one per open document. A recovery file is removed after a clean save, close or quit. When the app runs out of memory or is killed, logged out or loses its terminal, the save writes the same file. ws now exits with that save when the terminal is lost. At the next start both apps list the recovery files left behind and offer Recover, Discard or Later. The recovery file holds the current text of an open note, which stays open.
- Saving or opening a file in another format asks first when something would be lost. A save as text, RTF or Word lists what the format leaves out and asks "Save anyway?". After an RTF or Word file opens, the apps list what the reader left out.
- .pw n sets the paper width, in portrait. It affects printing only. Print, preview, RTF and Word export use it. The screen layout does not. RTF and Word imports do not add a .pw line.
- .cw n sets the character width in 1/120 inch. It applies to fixed-pitch fonts only; proportional fonts keep their own widths. .cw alone goes back to the font's widths. The Word export does not take .cw yet, and lists it as not taken.
- Strikethrough (^PX) is drawn on screen and in print and preview, in both apps. ws uses the terminal's strikethrough attribute where it has one, and the strikethrough colours otherwise.
- In WordTsar.app, copy and cut put the block on the pasteboard as RTF as well as plain text, and paste reads RTF with its formatting. A copy made in WordTsar.app pastes back with all its codes. A column block still copies plain text. ws is unchanged.
- In WordTsar.app, Option+key types its macOS character. Option+S types ß. Option+U then o gives ö. These Option keys keep their WordTsar meaning: K, Q, O, P, M (WordStar mode only), - and =.
- ws shows CJK characters, emoji and flags in two cells.
- ws starts faster. It reads the terminal capabilities from one infocmp run.
- The ws ruler keeps the marker under the caret column.
- The reveal codes pane shows the key help for ^K, ^Q, ^O and ^P.

**Changes**

- Changed: Preferences page setup is now used for the layout. The margins, the page offsets, landscape and the header and footer margins were stored but only the paper size was applied. A document's own dot commands still override them.
- Changed: header and footer margins come from Preferences. The default is 0.33 in, where the built-in value was 0.5 in. Headers and footers on documents without .hm or .fm move 0.17 in. Relative values, such as .hm +0.1i, count from the Preferences value in the same way.
- Changed: .pl follows WordStar 7. It is the length of the paper, and the text ends at .pl minus .mb, never past the paper. Before, the text ended at .mt plus .pl. Documents with .pl 66 on Letter do not change. A .pl shorter than the paper ends the text early on the same paper: .pl 60 on Letter ends the text at 9 in instead of 10 in. A .pl longer than the paper ends the text at the paper. +n and -n count from the page length in force, which is the paper height until a .pl sets it. A .pl that leaves no room for one line between .mt and .mb, such as .pl 0, is a dot command error and is ignored.
- Changed: Generate Table of Contents and Generate Index use the whole page setup of the document, so their page numbers follow the same margins, offsets and orientation as the printed pages.
- Changed: cpp_unicodelib is fetched at a pinned commit, the one 0.20.0 was built with, instead of master.

**Fixes**

- Fixed: ws built shell commands for printing, opening the PDF viewer and the thesaurus with the file name, printer name or word pasted in, so a file name like x$(touch pwned).ws could run a command. These programs now start without a shell, and each name reaches the program as one argument.
- Fixed: ws kept polling and spun when the terminal was lost. It now quits with the recovery save.
- Fixed: a WordStar file that ends with an ESC and one character, with no closing mark, lost that character.
- Fixed: DOS picture characters in a WordStar file under Windows-1252 were inserted as formatting codes. They now load as glyphs.
- Fixed: a WordTsar font record of another size ate the text after it. It is now skipped, and a record without a printable name, or with a size of 0 or over 999 points, adds no font.
- Fixed: a text save dropped variables, non-breaking spaces and line feeds. Variables are written as their &X& text, a non-breaking space as U+00A0 and a line feed as the document's line ending.
- Fixed: a UTF-8 text file whose 8192-byte sample ended inside a character was read with a legacy code page. The sample now ends before the cut character.
- Fixed: a UTF-16 or UTF-32 text file with a byte order mark loaded the mark as a character and could lose text. The mark is now skipped.
- Fixed: a text file that starts with "MZ" was refused as a program. Now a zero byte in the first 64 bytes is also needed.
- Fixed: the code page of a text file is guessed by votes. A high byte next to an ASCII letter votes for each of Windows-1252, CP437 and CP850 that reads it as an upper or lower case letter. Curly quotes and dashes at word edges vote for Windows-1252 only, a run of three or more box drawing bytes votes for CP437 and CP850, and a tie with Windows-1252 goes to Windows-1252. A Windows-1252 "KÄSE", "Ärger über Öl." and "He said “Hello” to me" and a CP437 "Menu═══════" were read with the wrong code page and now read right.
- Fixed: File > Save and Close did nothing on an unmodified document. It now closes it.
- Fixed: after a dot command was hidden, typing before the idle layout finished could leave the lines below one line off. The pending layout of the rest is kept.
- Fixed: spell check replace in overwrite mode overwrote the text after the word.
- Fixed: an RTF \upr group gave its ANSI fallback. It now gives the Unicode text.

**Known**

- The GUI scroll fix for the page scale right after a view or paper change is not included: it broke three scrolling tests. The other upstream changes not listed above are not included.
- DOS picture characters under Windows-1252 load as glyphs. They are dropped on save with the Unicode warning.
- The code page guess can still be wrong for short text. DOS text with only ß, Ä or Ü as its high letters, such as "Straße", reads as Windows-1252. Windows-1252 text with an apostrophe after a capital ("I’m", "DON’T"), a dash straight between letters, "…" or "€" after a letter, or French "l’école" can read as DOS. DOS text with ô, æ or Æ at the start or end of a word counts as quotes. A DOS box line with one or two bytes next to a letter reads as Windows-1252. Three or more accented capitals in a row in Windows-1252 count as a box line, and a CP437 table that mixes single and double lines reads as CP850.
- A recovery file keeps the text in the current code page. Characters outside it are lost, as in a .ws save.

## 0.20.0 (2026-12-07)

**Additions**

- Page Layout offers 6 x 9 in as a paper size.
- .sb on suppresses blank lines at the top of a page, so the first text line starts at the top margin. It applies from that line on, until .sb off. The default is off, and .sb alone means on. It affects printing, PDF export and ws print. The screen does not change (#120).

**Fixes**

- Fixed: Generate Table of Contents and Generate Index gave page numbers that differed from the printed pages. They are now laid out like the PDF, with the paper size, footnote space and note fonts (#115).
- Fixed: in an index, the comma and space after a bold page number were bold too (#116).
- Fixed: .cp did not count the footnotes already on the page, so the page did not break when it should (#117).
- Fixed: a .tc line after a .cp that started a new page got the old page in the table of contents (#118).
- Fixed: printing put the page on the macOS default paper, such as a 6 x 9 in page in the middle of Letter. Print now uses paper of the page size (#119).
- Fixed: inside an indented list, headers, footers, page numbers and footnotes moved in with the list. They now keep the margins of the document's first text line. Endnotes have not changed (#120).
- Fixed: a footnote could start on the page after its reference. It now starts on the same page. If no line of the note fits under the reference line, that line moves to the next page with the note. A long note still continues on the following page, and while it does, a new note can still start after its reference page (#120).
- Fixed: in Word export, LibreOffice rejected the file, .. and .ig comment lines showed as text, centred and right-aligned lines came out left-aligned, headers, footers and .lh line spacing were missing, and Word could offer to repair the file (#123).
- Fixed: Save As to a .docx or .rtf name writes a copy. The document keeps its name, its unsaved changes and its backup, so ^KS still saves the WordStar file. A failed Save As leaves the name as it was (#124).
- Fixed: a backup was written over by an older or unrelated document. Auto-save writes the backup only after a change. When NAME-bak.ws is newer than NAME.ws and differs from it, opening NAME.ws keeps it as NAME-bak-YYYYMMDD-HHMM.ws and says so. Files with other extensions get their own backup, such as NAME-docx-bak.ws, and a new untitled document no longer writes the previous file's backup (#125).
- Fixed: running the test suite added the word "xyzzyplugh" to the macOS spelling dictionary. The test now removes it, also a copy left by earlier runs (#128).
- Fixed: a save that failed partway, for example on a full disk, could destroy the file. Saves now write a new file next to it and replace the old one only when the new one is complete, so a failed save leaves the file as it was. A save into a folder that cannot be written fails with a message that names the folder and points to Save As (#126).
- Fixed: in ws, a table of contents or index that could not be written, for example in a read-only folder, stayed in the editor under the book's name, and ^KS wrote it over the book. ws now generates without changing the open document and names the files it cannot write. As in WordStar 7, neither app opens a generated file; the status line names the files written. Neither app generates from a .TOC, .TO1 to .TO9 or .IDX file, so a generated file is never written over its own source (#127).
- Fixed: with .sb on, a line at the top of a page holding only a variable such as &%& or only a note marker counted as blank, so the next line printed over it. It now keeps its height (#121).
- Fixed: a .tc or .ix line right before a line that moved to the next page with its footnote got the old page in the table of contents or index. It now gets the page where the next printed line lands. A .pa or a .cp that starts a new page after it still leaves it on its own page (#121).
- Known: while a long footnote is still continuing, a new note can start on the page after its reference (#121).
- Fixed: Save As Word dropped the .tb and ruler tab stops, so tables lost their columns in Word. Each paragraph now gets its left, right, centre and decimal stops at the places they print (#111).
- Fixed: opening a Word file lost its footnotes and endnotes. They now come in as WordTsar footnotes and endnotes at their places, with their text and formatting (#122).

## 0.19.1 (2026-11-27)

**Fixes**

- Fixed: Page Layout OK writes only the settings you changed, with .pr or=l or .pr or=p for the orientation you pick, and shows mm and cm values with their unit. Paper Size sets the Preferences paper size instead of writing a line nothing reads (#103).
- Fixed: under a locale with a decimal comma, such as German, measurements like .mt 1.5" were read as 1 and Page Layout wrote 1,50". Both apps now always use a decimal point (#103).
- Fixed: a paragraph on screen could be drawn from an old layout, with letters in the wrong places or lines on top of each other, until a cursor key (#109).
- Fixed: in WordTsar.app, scrolling with the trackpad stopped when scrolling slowly or coasting. The trackpad now scrolls by pixels, and small mouse wheel steps add up instead of being lost (#110).
- Fixed: after a menu command, WordTsar.app updates the screen as it does after the same key, so Find and Replace from the Edit menu shows the cursor at the last replacement (#112).
- Fixed: saving a document opened from a Word or RTF file no longer writes over the original. ^KS, ^KD and ^KX open Save As with NAME.ws in the same folder, and ws writes a real Word file when you save under a .docx name (#113).
- Fixed: opening a file, from the menu, Recent Files, Finder or Ctrl+O, no longer drops unsaved changes. Both apps ask whether to save first, Esc at Modern Ctrl+N's question cancels, ws's question before replacing a file defaults to No, and a failed write of a Word file is reported (#114).
- Fixed: ws asks before Save As replaces another existing file, with No as the default, a failed RTF write is reported, and a damaged .ws file is reported after it opens and saves through Save As with NAME-recovered.ws, so it is never written over (#114).

## 0.19.0 (2026-11-26)

**Additions**

- Column blocks. ^KN turns column mode on, so ^KC, ^KV, ^KY, ^K] and ^KZ work on the rectangle between ^KB and ^KK. ^KI turns column replace on. Both are in Edit > Editing Settings, and the macro settings ColMode and ColReplace work (#101).
- Footnote Font and Endnote Font, each with a size, in System Preferences > General. Notes are shown, printed and exported to RTF and DOCX in them. Without them, notes use the default font (#99).
- WordTsar.dmg holds ws and the templates folder as well as WordTsar.app (#108).

**Changes**

- Changed: ^OL, ^OX, ^OI, ^OO, ^OU, ^OF, ^OS, ^OR, ^ONA, ^ONC and ^ONV say they are not implemented, and ^OA says auto-align is always on. Optional Hyphen, Vertically Center, Type Word and Sort Block are enabled in the menus where the keys already worked (#100).
- Changed: ^KP, File > Print and Ctrl+P in Modern mode print instead of opening the print preview. ^QL checks from the cursor in both apps. ^ONI inserts an index entry. Keep Lines Together on Page asks for the line count and inserts .cp n. Thesaurus is enabled in ws. In Modern mode, Center Line and Right Align Line show Alt+O,C and Alt+O,] (#100).
- Changed: File > Print no longer saves the document first. In the GUI, Utilities > Spell Check Global no longer jumps to the top first (#100).
- Changed: F1 help for ^O, ^KP, ^QL, ^QJ and ^ON matches what the keys do. A macro that uses ^ONA, ^ONC or ^ONV no longer runs (#100).

**Fixes**

- Fixed: ^QF and ^QA now find a match at the cursor, forward and backward. ^L still starts one past the cursor. With the G option, ^QF searches the whole text (#95).
- Fixed: a backward search from a hard return could find a match after the cursor (#95).
- Fixed: DOCX export put styles, fonts, colours and notes in the wrong place after a non-ASCII character in a paragraph. Italics could run on and a note could be lost (#96).
- Fixed: footnote and endnote numbers show and print as superscript in the smaller size. In ws they have the superscript colour (#97).
- Fixed: Scroll Continuously Down and Define Paragraph Style are spelled correctly in the GUI menus. Insert > Extended Character shows ^P0, not ^PO (#100).
- Fixed: two tabs in a row no longer wrap the line at some tab stops, such as 1.35i. In ws, the text now lands at the second stop (#102).
- Fixed: in ws, rows of a table above a later .tb line showed at the later table's tab stops (#102).
- Fixed: in ws, text at right, centre and decimal tab stops now lines up on the stop (#104).
- Fixed: in ws, the tab stops and ruler no longer move when the document ends in another font (#104).
- Fixed: after a paste or block copy, paragraphs on screen could be drawn from their old layout until a cursor key (#105).
- Fixed: DOCX import dropped the text of links, tracked insertions, simple fields and content controls, including a table of contents kept in one. It also dropped runs holding only a tab or a space, and table cells lost text after a tab or line break (#107).

## 0.18.0 (2026-11-24)

**Additions**

- Footnotes and endnotes. ^ONF opens a footnote and ^ONE an endnote in a pane below the text. ^KD saves the note and closes the pane, ^KQ abandons it (#91).
- ^OND edits the note at the cursor. ^ONG goes to the next note (#91).
- Notes are numbered in document order. Footnotes restart at 1 on each page. .f# d numbers them through the document, .f# p restarts them. .f# n and .e# n set the start number or letter (#91).
- With ^OD on, a marker shows the first words of its note. Otherwise it shows the number (#91).
- Footnotes print at the foot of the page. Endnotes print at a .pe line, or after the last paragraph (#91).
- Footnotes and endnotes export to RTF and DOCX (#91).
- Closing a note that holds characters the code page cannot write shows a warning. You can keep the note open (#91).
- &%& gives the total page count (#87).

**Changes**

- Changed: File > Open and Save As add the file to Recent Files (#88).
- Changed: the spelling check dialog looks like WordStar 7's Spelling Check, with its option names and keys. The word shows in bold (#90).
- Changed: saving to a code page that cannot hold a character writes a plain stand-in. Curly quotes become ' and ", en and em dashes become -, the em dash is written as --, and the ellipsis becomes ... (#93, #94).
- Changed: a superscript digit the code page cannot hold is saved as a digit between ^T toggles (#93).
- Changed: the save warning counts only the characters that are lost (#93).

**Fixes**

- Fixed: deleting a note marker now deletes its note (#54).
- Fixed: ^P=, ^P+ and ^D open the font dialog on macOS 27 (#86).
- Fixed: the spelling check showed the wrong text after an em dash or a curly quote (#89).
- Fixed: Replace and Global Replacement in the spelling check now work. Text after the replaced word stays, and a marked block stays on its text (#90).
- Fixed: a column after a right, centre or decimal tab now starts at its own tab stop (#92).
- Fixed: an ellipsis at the start of a line is saved after a no-break space, so it is not read as a dot command (#94).

## 0.17.0 (2026-11-07)

**Additions**

- ^MP runs WordStar 7 macros (.WSM): Sub, Goto, Call, Return, Stop, PlayMacro, ChainMacro, Key, PauseForInput, PauseForKey, IfException (ACK, QRY, NCM, DEF) and the settings AutoRestore, Insert, CmdTags, HideDots, SetHelpLevel, ColMode, ColReplace and WSQuiet (#83).
- The whole macro, and every macro it plays, is checked first. If it uses something WordTsar does not have, nothing runs and the status line says "Not supported in WordTsar: <command>, line <n>" (#83).
- A runaway macro is stopped: macros played inside each other, Calls nested too deep, or too many statements without a key (#83).
- A macro can type the file name for ^KR and answer a question with the dialog keys up to F10 (#83).
- ^MP lists macro files with .WSM in upper case, too (#83).
- Macros from the Sawyer archive run if they pass the check (#83).
- New macros in templates/macros: CHWORDS and SCWORDS (word count of the chapter or scene), NEXTSC and PREVSC (next or previous # scene break), MARKPARA, DELPARA and MOVEPARA (mark, delete or move the paragraph), PLAINMS (em dashes, ellipses and curly quotes to plain text) and NBSPACE (non-breaking spaces to spaces) (#83).

**Changes**

- Changed: ^K, now works like ^K<: it removes the block markers (#83).
- Changed: NEXTCH and PREVCH keep the cursor in place after the last or before the first chapter (#83).

**Fixes**

- Fixed: a macro stops after a message or question it does not answer (#84).
- Fixed: SETUP, NEXTCH and PREVCH work with dot commands hidden and in page view (#84).
- Fixed: Writing Tools, AutoFill, Dictation and Emoji & Symbols are gone from the Edit menu (#85).

## 0.16.0 (2026-11-06)

**Fixes**

- Fixed: the WordStar index-item and paragraph-number codes are now kept when you open and save a file. They show as <Index> and <Para#> tags when command tags are on (^OD) (#74).
- Fixed: a .tc or .ix line that starts with a dot is now written to the generated file as a dot command. Index ones go at the top (#72).
- Fixed: the generated table of contents keeps formatting codes in its entries (#79).
- Fixed: numbered tables of contents are named name.TO1 to name.TO9, not name.T01 (#79).
- Fixed: page numbers in the table of contents and index come from the print layout, whatever ^OD shows (#79).
- Fixed: dot-command measurements accept units: i, in, ", c, cm, mm, p and pt. Brackets are accepted. With no unit, .lm .rm and .po are in columns, .mt .mb and .pl in lines, and .lh in 1/48 inch (#80).
- Fixed: .pf on, off and dis are accepted (#82).
- Fixed: ^F from the last word of a paragraph goes to the first word of the next paragraph. Before, it moved one character back (#78).
- Fixed: the text between ^K index marks is trimmed of punctuation at both ends (#78).
- Fixed: case conversion and sort keep tabs, bold and raw bytes in the block (#69).
- Fixed: ^KZ over whole lines no longer joins the last sorted line to the next line (#70).
- Fixed: SIGTERM, from kill or from logout, quits with an emergency save and no crash report (#68).
- Fixed: the app bundle now carries the version and the minimum macOS version (#23).

**Changes**

- Changed: ^PK now marks text for the index. Strikethrough is on ^PX only, and the generator reads the marks. Mark for Index is in the Insert menu in the GUI and ws (#73).
- Changed: the GUI Utilities menu has Generate Table of Contents and Generate Index. The files are written next to the source, as in ws (#77).
- Changed: .ul on and off underline or leave out the spaces between underlined words (#81).

**Additions**

- Added: macros. ^MR records a macro and ^MP plays one. While recording, Alt+- adds a pause and Alt+= stops. Playback stops at a pause and Enter continues. One undo removes a whole playback (#78).
- Added: macros are saved as .wsm files in the WordStar 7 macro language (Key("...") and PauseForInput). Real WordStar 7 can play them after you open one in Macros > Edit/Create and save it (#78).
- Added: ^MD edits a macro as text, ^ME renames it, ^MO copies it and ^MY deletes it (#78).
- Added: the Utilities > Macros menu in the GUI and in ws, and macro playback from the ws Opening screen (#78).
- Added: when the macros folder next to config.ini is missing, it is created with the default macros CHAPTER, SCENE, INDEX, NEXTCH and PREVCH (#78).
- Added: a new recording is saved in the macros folder next to the open document, if the document has one (#78).
- Added: a Find or Replace started from the menu while recording is recorded as ^QF or ^QA (#78).
- Added: Alt+- and Alt+= (Option+- and Option+= in the GUI) type an en dash and a not-equal sign when not recording (#78).
- Added: ws trims spaces around a macro name (#78).
- Added: Option+M is the ws key for the ^M chord. Set Option as Meta in the terminal (#78).
- Added: the templates folder, with the book template BOOK.WS and the macros SETUP, CHAPTER, SCENE, INDEX, NEXTCH and PREVCH (#71, #78).

## 0.15.0 (2026-11-05)

**Fixes**

- Fixed: Write Block to File (^KW) from a WordStar document now writes a WordStar file. Before, it always wrote plain text (#56).
- Fixed: a letter followed by a combining mark that the code page can't hold now saves as the letter, not lost. Only the mark is dropped, as in ^KW (#61).
- Fixed: control bytes in a text file now survive open and save unchanged. They show as ^B, ^[ and so on instead of formatting. A tab pasted into a document is now a real tab (#59).
- Fixed: a text file now ends at its first 0x1A. Anything after it is hidden and written back unchanged when you save as text (#50).
- Fixed: spell check Replace no longer doubles punctuation that already follows the word. "evtl.." becomes "evtl." (#17).

**Changes**

- Changed: ^KW has a Copy in ASCII Format check box. Ticked, it strips the formatting and writes plain text with tabs as spaces. The GUI uses the macOS save panel with the box. The TUI has its own dialog with a file name field and the box (#56).
- Changed: ^KW from a text document writes text, with tabs and dot lines as they are. The box shows ticked and cannot be changed (#56).
- Changed: ^KW in append mode to a WordStar file adds the block at the end of the text, without a second header. Appending to another file adds text (#56).
- Changed: ^KW gives the code page warning for every WordStar-format write. If you decline, nothing is written (#56).
- Changed: ^KW append writes a temporary file and renames it over the target, so a failed write leaves the target as it was. The target keeps its ACL and extended attributes (#56).
- Changed: the GUI no longer shows a splash screen at startup. The About box now shows the WordTsar logo beside the same About text as ws, and ends with the Qt version (#64).
- Changed: the app now states the oldest macOS it runs on. That version is taken from Qt (#23).
- Changed: the download now contains Qt, so WordTsar runs on a Mac without Homebrew. The terminal version, ws, is in the zip too.

## 0.14.3 (2026-11-01)

**Fixes**

- Fixed: a WordStar paragraph that starts with a soft tab and then a period now loads as text instead of being read as a dot command (#35).
- Fixed: extended characters written as ESC, a byte below 0x20 and FS now load as the matching graphic character under CP437, CP737 and CP850 (#43).
- Fixed: files that are binaries, plain text or UTF-8 are no longer opened as WordStar documents.
- Fixed: the file type check now also accepts a WordStar 4 word with an accented letter before a tab, ESC, 0x1A or a style toggle.
- Fixed: a WordStar 5 or later header that is larger than the file is no longer accepted as WordStar.
- Fixed: a crash when pasting RTF from the clipboard before a file is opened (#52).
- Fixed: the document no longer flickers behind the file dialog in the GUI, and the TUI file dialog fills the screen (#39, #38).
- Fixed: footnotes, endnotes, annotations and comments now load and save back unchanged (#47).
- Fixed: a file opened as text is saved as text in the GUI and the TUI (#51).
- Fixed: the save format follows the last save with a WordStar or text extension. Saving as RTF or DOCX leaves it as it was (#51).
- Fixed: plain-text saves no longer contain internal marker bytes. Tabs stay tabs (#51).
- Fixed: a tab in a text file now loads as a tab (#51).
- Fixed: a text file keeps its line endings when it is saved. New text files, Write Block to File and clipboard copy use LF (#51).
- Fixed: a text save that fails to write is now reported (#51).
- Fixed: Opening-screen entries without an action are drawn like the other entries (#24).
- Fixed: Alt plus a letter no longer runs Opening Menu commands (#24).
- Fixed: Escape on the Opening screen does nothing. X exits (#24).
- Fixed: Tab on the Opening screen cancels a pending print, index or table of contents request. Choosing one of the three replaces the pending one (#24).
- Fixed: a pull-down menu entry that WordTsar does not implement closes the menu, so the message is not hidden at 24 rows (#24).
- Fixed: an error message such as a failed backup stays visible when WordTsar says an entry is not available, and when you switch between the Opening screen and the edit screen (#24).
- Fixed: terminal keys that WordTsar does not know, such as Shift+Tab and Ctrl+arrows, are ignored. They used to act as Escape (#58).
- Fixed: Alt+Backspace and Alt with an accented letter are ignored instead of acting as Escape (#58).
- Fixed: ESC ESC is read as one Escape (#58).
- Fixed: the arrow keys, Home and End work when the terminal is in application cursor mode (#58).
- Fixed: printing and the printer lookup (lpstat) wait at most one second (#58).
- Fixed: the Opening status box shows free disk space in decimal GB, matching Finder (#60).

**Changes**

- Changed: help level 4 is the default for new configurations. Existing configurations keep their level (#24).
- Changed: at help level 4 the TUI Opening screen shows the menu bar File, Utilities, Additional and Help over a four-column file list, instead of the command panel. F10, Alt+letter and the plain letters F, U, A and H open the menus (#24).
- Changed: the Help menu has Help (F1) and Change Help Level. F1 F1 no longer changes the level at level 4 (#24).
- Changed: Recent Files, System Preferences and About WordTsar are in the File, Utilities and Help menus of the Opening screen (#24).
- Changed: help levels 0 to 3 keep the classic Opening Menu, now in the WordStar 7 layout with its box and title row. G (recent files), V (preferences) and W (about WordTsar) are added (#24).
- Changed: the Opening file list shows sizes in k, M and G, a "/" after folder names, and shortened names that keep the extension (#24).
- Changed: the Opening file list starts in the folder ws was started from, unless Default Directory is set (#24).
- Changed: the Opening screen colours follow the active colour preset (#24).
- Changed: menu hotkey letters and highlighted entries use colour only, with no bold (#55).
- Changed: the Opening file list shows no selection until you use it. Then a highlight bar follows the arrow keys, a click or letter focus. Enter opens the highlighted entry (#24).
- Changed: a click on a file in the Opening file list opens it. At help levels 0 to 3 a click on a panel entry runs it (#24).
- Changed: Opening screen and menu entries that WordTsar does not implement show "Not available in WordTsar" on the status line (#24, #55).
- Changed: the TUI About box starts with "A WordStar 7 clone for the 21st century.", lists the open-source components with their licences and shows the trademark line. It scrolls, the OK button stays visible, and it uses the dialog colours (#58).

**Additions**

- Added: the colour setting "Selected hotkey" in System Preferences, for the hotkey letter of a highlighted menu entry (#55).
- Added: ws shows a startup screen for 1.5 seconds or until the first key. It shows the WordTsar title, the version, the credits, a system line (macOS version, chip, terminal and its size, and the default printer or Printing to PDF), what the app uses from macOS, the licence and the trademark note (#58).
- Added: keys typed during the startup screen go to the Opening screen. When ws starts with a file name they are dropped. Escape only ends the startup screen (#58).
- Added: the preference "Show startup screen" in System Preferences. It is on by default (#58).

## 0.14.2 (2026-10-30)

WordTsar is still Beta, but I think it is a stable version even if there is a lot of work to do to reach 1.0 - which I would call the first release.

**Fixes**

- Fixed: the title bar kept the previous document's name after opening another file, saving under a new name, or closing. It now shows the file being edited.
- Fixed: Save and Close (^KD) now returns to the Opening screen, as in WordStar 7 (#32).
- Fixed: Save from the unsaved-changes prompt on an untitled document now asks for a file name instead of saving to Unknown.ws, and a named document is saved in its own folder (#37).

**Changes**

- Changed: the Find and Replace dialogs use the WordStar 7 wording ("Find and Replace", "OK", "For Next Occurrence", "Entire File/Global", "Use ? Wildcard Character", "Don't Ask", and so on) (#29, wording only).

## 0.14.1 Beta (2026-10-27)

**Fixes**

- Fixed: a tab inserted with the Tab key, a center tab or a right tab saved uninitialized bytes into WordStar files. It now saves zeros.

## 0.14.0 Beta (2026-10-10)

### Merged from upstream WordTsar 0.5.1850

This release brings in the bug fixes and the editor-core work from Gerald Brandt's WordTsar 0.5.1850 (the upstream this fork started from), adapted to the macOS builds and tested against the existing suites.

**Fixes**

- Fixed: a paragraph containing a very long unbroken run of text (a grapheme over 255 bytes) could be measured and edited wrongly; long multi-byte paragraphs are also faster to navigate.
- Fixed: a malformed or truncated WordStar file could crash the loader or load garbage; truncated files now end cleanly, damaged notes are dropped, and a failed save is reported instead of silently ignored.
- Fixed: an RTF file with content outside its document group could crash the importer.
- Fixed: a WordStar color index outside the palette, and white itself, came out as the wrong color.
- Fixed: a plain-text file with invalid UTF-8, or an oversized one, was not rejected safely.
- Fixed: `.rr` could set a right margin past the paper edge; the margin is now clamped, and a ruler too narrow to use is reported as an error.
- Fixed: deleting at the very end of a document could remove the end-of-file marker and corrupt the undo history.
- Fixed: the document could show as modified after undoing back to the saved state; it now follows the undo history.
- Fixed: a failure to write the backup copy was silent; it now shows on the status bar.
- Fixed: the page count could include empty trailing pages, and leaving a dot command line could leave the following paragraphs laid out stale.
- Fixed: the emergency save now writes next to the document.

**Editor core**

- **Block and place markers are positions, not text.** `<B>`, `<K>` and `<0>`..`<9>` are no longer characters in the document: they never appear in undo, never mark the document modified, never print and are not written to files. They are shown inline before the marked character. `^KH` hides a block together with its markers, and a document's block and bookmarks are restored exactly on reopening (previously they could drift, and a bookmark at the very start was lost).
- **Reveal codes never change the layout.** Showing formatting codes no longer re-wraps the document, and the Show Formatting pane wraps the same as the page. The code badges sit beside the text; the GUI scrolls sideways to keep the caret in view.
- **Word count** counts real words (Unicode word boundaries), is kept per paragraph, and no longer lags behind by a background timer. An empty document is 0 words.
- **Default font** from Preferences is now applied at startup in both the GUI and the terminal UI. The generic Monospace family maps to the system fixed-width font, and Times and Courier no longer fall back to another font on macOS.
- **Headers and footers** are built per page from their stored definitions, each with its own page's margins, always in the default font, and without disturbing the document's formatting state. A header defined mid-document now keeps the earlier pages unchanged. Automatic page numbers (`.pg`, `.pc`) are unchanged.
- **Undo and Redo** share one implementation in the GUI and the terminal UI.

## 0.13.0 Beta (2026-09-07)
.hy auto-hyphenation implemented which makes it look right instead of leaving rivers of whitespace
^OE soft hyphen, ^OH auto-hyphenation toggle
Fixed: pasting from the system clipboard in the terminal UI (^K[) could leave a stray empty paragraph behind when the copied text used Windows-style line endings.
Fixed: GUI Spell Check could show the wrong word for a word near the start or end of a paragraph — truncated, or with a stray character from the neighboring word.

## 0.12.0 Beta (2026-09-05)

### Print Preview and Print now use Apple's own PDF viewer

Fixed: printing from the GUI could cut off or misalign a page. Print Preview and Print now build a real PDF and show it in Apple's built-in PDF viewer, with zoom, page navigation, and its own Print button.

### Five new writing tools

- **Thesaurus (^Q J)** — look up synonyms for the word at the cursor.
- **Write Block to File (^K W)** — save a marked block to its own file, without touching the rest of the document.
- **Sort Block (^K Z, then A or D)** — sort the paragraphs in a marked block alphabetically, ascending or descending. (Descending can misplace one character if the block sits with no other text directly before or after it; ascending, and whole-document blocks either way, are unaffected.)
- **Temporary Indent (^O G)** — indent the current paragraph one more tab stop; press again to add another, or move past the paragraph to return to normal.
- **Center Text Vertically (^O V)** — center the text between the cursor and the next page break vertically on the page.

### Other fixes and changes

- Fixed: a paragraph with word wrap turned off (`.aw off`) could run past the bottom of the page without starting a new one.
- Fixed: a page break could land in the wrong place partway through a paragraph that mixed different font sizes.
- Fixed: quitting the app after opening or saving a file elsewhere could silently change your Default Directory preference to that folder.

## 0.11.0 Beta (2026-09-04)

### Menu items now match the keyboard, in both keyboard modes

Fixed: some menu items could trigger the wrong command when using the Modern/CUA keyboard mode instead of WordStar mode. Menu clicks now always do what their label says, in either mode.

### Other fixes and changes

- **^K R / Insert File** now inserts the chosen file at the cursor, matching real WordStar 7 — use **File > Open** to replace the whole document instead.
- **Sentence Case (^K .)** now capitalizes the first letter of each sentence and lowercases the rest, instead of capitalizing every word.
- **New dot command `.pc`**: sets the column where automatic page numbers print, instead of always centering them.
- Removed several menu items that had no effect when clicked (Mark Text for Index, Spell Check Rest of Notes, Column Break, Language Change, Repeat Keystroke, Note Options Starting Number/Convert at Print, Style Settings, Current Drive, Variable > Line), along with Reformat Paragraph (^B) — not needed, since WordTsar reflows text automatically as you type.
- The terminal UI's Header, Footer, Keep Lines Together, and Switch Modes menu items now work — these already worked from the keyboard, they just weren't reachable from the menu.

## 0.10.3 Beta (2026-09-02)

### DOCX import fixes

- Fixed: a table whose first row used certain Word formatting (content controls) could import with the entire table missing.
- Fixed: multi-level numbered lists using combined numbering (e.g., "1.1.") could show literal placeholder text instead of real numbers, and a restarted list level could ignore its intended starting number.
- Fixed: an empty table-of-contents or index entry produced a blank line in the generated file.

## 0.10.2 Beta (2026-09-01)

### Table of Contents and Index entries now insert real text

**Insert > TOC Entry** and **Insert > Index Entry** now prompt you for the entry text, matching the WordStar 7 manual. Previously these inserted an empty placeholder.

## 0.10.1 Beta (2026-09-01)

### GUI's Open/Save dialogs now start in your default folder

Fixed: the GUI's Open and Save dialogs opened somewhere unexpected instead of your configured default folder (or `~/Documents`). The terminal UI already did this correctly.

## 0.10.0 Beta (2026-09-01)

### Real table of contents and index generation

The terminal UI's Opening Menu **I** (index) and **T** (table of contents) commands now work. Pick a document, and every `.tc`/`.ix` entry in it is collected and written to a real output file — `name.TOC` (or `name.T01`–`name.T09` for numbered tables) and `name.IDX` — which then opens for editing.

- Table of contents entries support a `#` placeholder that's replaced with the real page number, and leading-space indentation.
- Index entries support `+` (bold page number), `-` (cross-reference, no page number), and `,` (sub-entry).
- Not yet supported: "Index Every Word" auto-indexing, and page-range/odd-even filters.

## 0.9.0 Beta (2026-09-01)

### DOCX import: real tables, numbered lists, and tab stops

- Tables now import with their actual content — previously a table produced an empty placeholder marker.
- Numbered and bulleted lists now keep their numbers/bullets on import, including multi-level lists. (Since WordStar has no live numbering field, the numbers won't automatically renumber if you edit the list afterward.)
- Custom tab stops (centered, right-aligned, decimal-aligned) now carry over correctly instead of being dropped.
- Fixed a crash opening some DOCX files with unusual style definitions.
- Paragraph borders and shading are still not supported — WordStar has no equivalent formatting to convert them to.

## 0.8.0 Beta (2026-09-01)

### Terminal UI now finds your installed fonts correctly on macOS

Fixed: the terminal UI (`ws`) couldn't find installed fonts on macOS, so printing always used a generic substitute instead of your actual font.

### New splash screen

Both the GUI and terminal UI open with updated splash artwork.

## 0.7.6 Beta (2026-09-01)

### Fixed: garbled accented characters in terminal UI PDF printing/preview

Printing or previewing a document from the terminal UI could corrupt accented characters (ü, ä, ö) and curly quotes in the resulting PDF. Fixed.

## 0.7.5 Beta (2026-09-01)

### Help and keyboard layout corrected to match real WordStar 7

Contextual help now lives on **F1** — press F1, then any command key, for a one-line description. **F1 F1** cycles through 5 help detail levels. Date/time/filename/macro insertion moved to **^M** (the real WordStar 7 Macro Menu). On the GUI, **⌘/** also opens help, and Preferences moved to **⌘,**. See [KEY_MAPPING.md](KEY_MAPPING.md) for the full reference.

### Terminal UI Opening Menu now matches real WordStar 7

The letter grid now matches WordStar 7 exactly. **P** prints a file directly from the menu; **?** shows version, current directory, and free disk space.

### Fixed in this release

- The Opening Menu's key-letter color is now easier to read on a dark terminal background.
- Date/time/filename/macro insertion from several GUI and terminal UI menu items had silently stopped working after the ^M change above — fixed.

## 0.6.1 Beta (2026-08-31)

### Real printing, not just preview

**File > Print** on the GUI now opens the system print dialog and prints directly. The terminal UI's `^KP` now picks a default printer automatically when there's only one, and prompts otherwise.

### Reliable Preferences, Find Again, and Fullscreen shortcuts on macOS

macOS reserves F1/F2, F3, and F11 for its own use, so they didn't always reach the app. **⌘,**, **⌘⌃F**, and **⌘G** are now the primary shortcuts for Preferences, Fullscreen, and Find Again; the F-keys still work if you've freed them in System Settings.

### Spell-check language now applies correctly on macOS

Fixed: the Spell Check Language preference was ignored.

### WordStar comment lines survive Save As Word

`..` and `.IG` comment lines used to be dropped when saving as `.docx`. They're now preserved and round-trip correctly.

### Also fixed

- Splash screen and main window now open centered on the same screen.
- About dialog now shows the correct version, this fork's GitHub link, and an accurate list of included libraries.
- New documents default to `~/Documents` instead of your home folder, unless you've set a different default in Preferences.

## 0.6.0 Beta (2026-08-30) — macOS fork

This fork trims WordTsar down to a macOS-only build. See the [README](README.md) for the full framing; the highlights:

### Save As Word (.docx)

WordTsar can now write `.docx` files, not just read them. **File > Save As** offers Word format alongside WordStar and RTF. Tables and headers/footers aren't covered yet.

### Terminal UI, buildable again

The `ws` terminal UI builds alongside the GUI. See [BUILDING.md](BUILDING.md#build-targets) for how to choose between the GUI, the TUI, or both.

### Fixed

- A crash in the macOS spell checker when adding a word to the dictionary.

### Removed

- Windows and Linux project files, build scripts, and packaging assets. Full cross-platform support remains available from the original project at [wordtsar.ca](http://wordtsar.ca).

## 0.5.1804 Alpha (2026-03-01)

### New Layout and Rendering Engines

Completely rewritten layout and rendering engines for improved performance, accuracy, and future capabilities.

Performance difference is good. Version 0.3 took about 800ms to lay out a full novel of around 110,000 words. Version 0.5 does the same novel in about 430ms.

### Wordwrap

Wordwrap now behaves a little more like Word or LibreOffice Writer, etc. WordStar would not wrap a solid line of characters — a single really long line would be made. We now wrap at the right margin instead of doing that.

### Recent Files

Recent files are remembered for easy file loading.

### Keyboard handlers

- WordStar keyboard handler (default)

- Microsoft Word/CUA keyboard handler **(very much untested)**

Changing keyboard handlers does not change how WordTsar works — it's still a WordStar clone. So don't expect MS Word style selection block handling, etc.

### New layout/formatting commands

| Keys | Menu | Action | MS Word (CUA) Matches |
| - | - | - | - |
| ^O\< | Alt-L-L | Left Justify Paragraph Toggle | ^L |
| ^O= | Alt-L-N | Center Justify Paragraph Toggle | ^E |
| ^O\> | Alt-L-G | Right Align Paragraph Toggle | ^R |
| ^O+ | Alt-L-J | Justify Paragraph Toggle | ^J |

### Editor Color Configuration

Full color configuration of editor components.

### System Preferences

New comprehensive preferences dialog. Accessible from File Menu (Alt-F-E) or F1. If your terminal (XFCE Terminal for example) intercepts F1, you'll have to edit the terminal preferences.

### Configuration File

New configuration file. No data is copied from the old configuration to the new.

- Linux: `$XDG\_CONFIG\_HOME/wordtsar/config.ini` → `~/.config/wordtsar/config.ini` → `./config.ini`

- macOS: `~/Library/Application Support/WordTsar/config.ini` → `./config.ini`

- Windows: `%APPDATA%\\WordTsar\\config.ini` → `.\\config.ini`

The old config file \<HOME\_DIR\>/WordTsar.ini is not copied and it is not deleted.

### Undo/Redo

Full undo and redo support. ^U for Undo, Ctrl+Alt+U for Redo.

### Page Mode

New page display mode shows documents with visual page breaks. Toggle between page and continuous modes with ^OT. A Show Formatting pane can be opened and closed with ^OD (a cheap WordPerfect Reveal Codes). Not feature complete.

### Page Numbering

- Page number formats: Arabic (1, 2, 3), Roman lower (i, ii, iii), Roman upper (I, II, III)

- Set custom starting page number

### New Dot Commands

- .lh (Line Height)

- .aw (Auto Word Wrap)

- .op (Omit Page Numbers)

- .pl (Page Length)

- .pn (Page Number with format)

- .pr (Printer Orientation)

- .pg (Print Page Numbers)

- .sr (Sub/Superscript Roll)

- .cp (Conditional Page Break)

- .tb (Extended Tab Stops with type prefixes)

- .rr (Extended Ruler with type prefixes)

### Variable Expansion

Variables now expand during display and in headers/footers:

- `&@&` - Current date

- `&!&` - Current time

- `&\#&` - Page number

- `&\_&` - Line number

- `&\*&` - Filename

- `&:&` - Drive letter

- `&.&` - Directory

- `&\\&` - Full path

### RTF Import/Export

Large improvements to RTF import and export including Unicode support, paragraph formatting, header/footer preservation, and codepage handling.

### Spell Check

- Spell check individual word ^QN

- Spell check typed in word ^QO

### Top Status Bar

Items are clickable to select font, set attributes, and alignment.

### Bottom Status Bar

Insert/Overwrite and Page number are clickable items.

### Backup file changed

Backup file changed from *filename.ws-bak* to *filename-bak.ws* so it can be opened easily by WordTsar.

### International Input

CJK (Japanese, Chinese, Korean) and Thai input method support.

### Terminal Interface

Run from a shell or via ssh. ***Pre-alpha***. There is some mouse support, but it's patchy at best. Some dialogs require mouse and keyboard for navigation and/or selection. Use at your own risk. Executable name is **ws** (GUI executable name is **WordTsar**).

- **note**: TUI is not designed to work over a serial interface to a terminal (such as vt-100, Wyse-60, etc)

### Math Expressions in Dot Commands

Dot commands now support full arithmetic with unit-aware calculations. Use expressions like `.rm 4c + 2i` to mix centimeters and inches, `.po 8 \* 2i` for multiplication, or `.lm +2c` to adjust margins relative to their current value. All margin, page setup, and tab commands support math with inches, centimeters, millimeters, and points. (Limitation: addition and subtraction can mix measurement units, e.g. .5i + 2c. Multiplication and Division cannot, and the dot command will be marked as an error.)

### Wordstar files

If a file being loaded doesn't have a known extension, WordTsar will do its best to figure out if it is a WordStar file and load it. If that fails, it will load as plain text.

If saving as WordStar will result in data loss, a dialog will be displayed.

Known extensions for WordStar files are .ws, .ws3, .ws4, .ws5, .ws6, .ws7, .ws8

### Bug Fixes

Multiple bug fixes, some in the ticket system on Sourceforge, most not.

## Notes

### .rr command

The .rr command currently assumes everything is Courier New 12 point font, so each dash (-) represents 144 twips or 0.1 of an inch (2.54 mm) — the width of a single Courier New 12 point character. As far as we can tell, WordStar 7.0D also uses 0.1 of an inch.

The .rr command has been extended with tab types. ^ is a center align tab, and \> is a right align tab. For example:

`.rr l----------!----------\#----------^-----------!--------\>------------r`

### .tb command

The .tb command has been extended with tab type prefixes. ^ is center tab, \> is right aligned tab, and \# is decimal aligned tab. For example:

`.tb 1.0i ^2.1i 3i \>5i \#6.0i`

Numbers with no measurement specifier (i for inches, etc) default to column positions where each column is assumed to be 144 twips or 0.1 of an inch (2.54 mm) — the width of a single Courier New 12 point character.

## 0.4.1505 Alpha (2025-10-03)

- Core changes and foundational work

- UTF-8 in-memory document storage

- Unicode version 16 support

- Linux, Windows, and macOS builds
