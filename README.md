# tkeditor

**[Download tkeditor.exe for Windows x64](https://github.com/Tkap1/tkeditor/raw/refs/heads/main/tkeditor.exe)**

A tabbed Windows text editor written in C17. It uses Win32 for the window, dialogs, clipboard and input, and Direct3D 11 for rendering.

This is programmed entirely by GPT Astra 6.3 (with very minimal direction given, check **[AGENTS.md](https://github.com/Tkap1/tkeditor/raw/refs/heads/main/AGENTS.md)**).

All the design (except for a few visual things) is done by me.

## Commands and shortcuts

Press **F1** and type a command name or its internal name to filter the palette. The table shows default shortcuts. A dash means the command has no default shortcut. See [Keybindings](#keybindings) to remap commands.

| Command | Key | Brief explanation |
| --- | --- | --- |
| Command Palette | F1 | Search and run commands. |
| New File | Ctrl+N | Start a blank tab. |
| Open File | Ctrl+P | Filter workspace files by name or browse with the Windows file dialog. |
| Switch Between Header and Source | Ctrl+I | Open the matching C/C++ file in the same folder. |
| Previous / Next Tab | Ctrl+Page Up / Ctrl+Page Down | Cycle through open tabs. |
| Switch Tab | Ctrl+Tab / Ctrl+Shift+Tab | Choose an open tab by recent use. Release Ctrl to switch. |
| Save | Ctrl+S | Write the active file, choosing a name if needed. |
| Save As | — | Save the active document under a different name or path. |
| Close File | Ctrl+W | Close the active tab. |
| Reopen Closed File | Ctrl+Shift+T | Reopen the most recently closed file. Press again for earlier files. |
| Open Global Settings | — | Open the `.tkeditor` beside the executable. |
| Open Local Settings | — | Open the launch directory's `.tkeditor`. |
| Exit | Alt+F4 | Close the editor and prompt for unsaved changes. |
| Find | Ctrl+F | Count matches in the current document. Press Enter to select the first. |
| Find and Replace | Ctrl+H | Review and replace matches one at a time in the current file or workspace. |
| Find Next | F3 | Select the next match of the last submitted search. |
| Find Previous | Shift+F3 | Select the previous match. |
| Global Search | Ctrl+Shift+F | Search workspace files with fuzzy matching or regex. |
| Go to Symbol | Ctrl+Shift+O | Filter symbols in the current file or the workspace. |
| Go to Definition | Ctrl+O | Jump to a likely C/C++ definition for the identifier at the caret or pointer. |
| Show Function Hints | Hold Alt | Show parameter names and types inline at C/C++ calls. |
| Toggle Git Diff | - | Compare the current file with HEAD in a synchronized panel. |
| Focus Left Panel | Ctrl+1 | Return to the editable file. |
| Focus Right Panel | Ctrl+2 | Focus the read-only diff when visible. |
| Go to Line | Ctrl+G | Jump to the start of a numbered line. |
| Go to Function Start | Ctrl+J | Jump to the function declaration. Press again to jump to its closing brace. |
| Go Back | Alt+Left | Return to the previous line or file in cursor history. |
| Go Forward | Alt+Right | Revisit the next position in cursor history. |
| Toggle Line Bookmark | Ctrl+Shift+X | Mark or unmark the primary caret's line. |
| Next Bookmark | Ctrl+Shift+C | Cycle through marked lines across files. |
| Insert Snippet | Ctrl+L | Insert a text template with Tab stops. |
| Run Python Snippet | — | Choose and run a script from settings. |
| Undo | Ctrl+Z | Reverse the last edit. |
| Redo | Ctrl+Y / Ctrl+Shift+Z | Reapply an undone edit. |
| Select All | Ctrl+A | Select the entire document. |
| Cut | — | Move selected text to the clipboard. |
| Copy | Ctrl+C | Copy selected text to the clipboard. |
| Paste | Ctrl+V | Insert clipboard text at each cursor, replacing selections. |
| Delete Line | Ctrl+X | Remove current or selected lines without changing the clipboard. |
| Quick Swap | Ctrl+Q | Cycle selected text or a matching value at each cursor through a configured list. |
| Toggle Line Comment | Ctrl+Slash | Comment or uncomment the current or selected lines at every cursor. |
| Move Line Up | Alt+Up | Shift current or selected lines up one row. |
| Move Line Down | Alt+Down | Shift current or selected lines down one row. |
| Duplicate Line Above | Alt+Shift+Up | Copy current or selected lines above the originals. |
| Duplicate Line Below | Alt+Shift+Down | Copy current or selected lines below the originals. |
| Add Next Occurrence | Ctrl+D | Select the current word or add the next match to the selection. |
| Skip Current Occurrence | Ctrl+K | Move only the active selection to the next match. |
| Add Cursors to Line Ends | Ctrl+Shift+L | Place a cursor at the end of each selected line. |
| Add Cursor Above | Ctrl+Alt+Up | Add a cursor above the topmost one at the preferred column. |
| Add Cursor Below | Ctrl+Alt+Down | Add a cursor below the bottommost one at the preferred column. |
| Keep Active Cursor | Escape | Remove the other cursors. |
| Move Caret | Arrow keys | Move one character or line. |
| Move by Page | Page Up / Page Down | Move the caret by one screen. |
| Line Start | Home | Toggle between the first non-whitespace character and column 1. |
| Line End | End | Move to the end of the line. |
| Move by Word | Ctrl+Left / Ctrl+Right | Move to the previous or next word boundary. |
| Move by Block | Ctrl+Up / Ctrl+Down | Skip the adjacent run of blank or nonblank lines. |
| Go Up One Scope | Ctrl+7 | Jump to the nearest nonblank line above with less indentation. |
| Same Indent Up / Down | Ctrl+8 / Ctrl+9 | Jump to the previous or next nonblank line at the same indentation. |
| Document Start / End | Ctrl+Home / Ctrl+End | Jump to the beginning or end of the document. |
| Extend Selection | Shift+movement key or Shift+click | Select from the anchor to the new caret position. Dragging also selects text. |
| New Line | Enter | Start a line with matching indentation. |
| Insert Tab | Tab | Indent a multiline selection, insert a tab or advance to the next snippet stop. |
| Unindent | Shift+Tab | Remove one leading tab per selected line or cursor line, or go back one snippet stop. |
| Delete Character | Backspace / Delete | Delete before or after the caret. |
| Delete by Word | Ctrl+Backspace / Ctrl+Delete | Delete to the previous or next word boundary. |
| Scroll | Mouse wheel | Scroll the document vertically. |
| Increase Font Size | Ctrl+Numpad + | Enlarge text by one point across tabs and dialogs. |
| Decrease Font Size | Ctrl+Numpad - | Shrink text by one point across tabs and dialogs. |

### Git diff

Press **F1** and run **Toggle Git Diff** (`toggle_git_diff`). Run it again to turn it off. Git must be on PATH. The command looks for a `.git` directory or worktree file above the current file. Outside a repository it leaves the editor unchanged.

The left side stays editable. The right side shows only changes from `git diff HEAD` for the saved file, including staged and unstaged changes. Save to include your latest edits. The comparison also refreshes on tab switches, file reloads and when the editor regains focus.

The right panel lists only changed lines. Red removals carry their original line numbers and green additions carry their current line numbers. Small edits get stronger highlighting on the changed spans. Three full-width rows of hyphens separate groups with five or more unchanged lines between them. Selection, copying and navigation skip these dividers.

Click the right panel to review changes. Arrow keys, Home, End, Page Up, Page Down, Shift selection, Select All and Copy work there. Ctrl+Up and Ctrl+Down jump between change groups. The left panel centers the corresponding line and moves its caret to the matching column, stopping at the end of shorter lines. Leaving diff mode keeps the caret there. Horizontal scrolling in the diff moves the left panel to the same column. For a deletion the editor shows the point where the lines were removed. The mouse wheel scrolls the panel under the pointer.

Find, F3 and Shift+F3 search the active panel. Go to Line in the diff uses the displayed numbers and prefers the current version when both versions have the same number. The diff is read-only. Press **Ctrl+1** (`focus_left_panel`) to resume editing or **Ctrl+2** (`focus_right_panel`) to return to the diff.

The title bar shows **[Git diff]** while the mode is on. Switching files keeps the mode active. Files with no text diff, including clean and untracked files, use the full width. Repositories without a first commit have no HEAD to compare against.

## Build and run

Use Windows 10 or 11 with the system ICU library (`icu.dll`), Visual Studio 2022 or Build Tools, the MSVC x64 C/C++ tools and the Windows SDK including `fxc.exe`, `icu.h` and `icu.lib`. From PowerShell in this directory, run

```powershell
.\build.bat
.\tkeditor.exe
```

The `src/` directory contains the editor's C source, headers, tests, shaders, resource script and icon. Run `build.bat` from the project root. The script uses the current Visual Studio developer environment or locates one with `vswhere`. It writes generated shader headers and build outputs to `build/`. The Windows SDK resource compiler embeds the T icon (`src/tkeditor.ico`, ten sizes from 16 to 256 pixels) and the root `.tkeditor.example` template through `src/tkeditor.rc`. After the build and any requested tests succeed, the script copies `tkeditor.exe` to the project root. The executable needs no external icon, shader files or font atlas.

You can rebuild while the root `tkeditor.exe` is running. If Windows blocks overwriting it, the script moves the old executable to `build/tkeditor-old-*.exe` and installs the new one. Open sessions keep running the old version until you restart them.

Run `.\build.bat test` to rebuild and run the tests. They exercise range edits, selection restoration, undo branches, line indexing across 5,000 edits, tabs and surrogate pairs. A hidden Win32 window receives keyboard input. The tests read rendered glyphs back from Direct3D and check resizing. Native dialogs and the system clipboard still require manual testing.

Save tests compare the exact bytes on disk against independently prepared files. They cover 60 combinations of UTF-8 with and without a byte order mark, Windows-1252, empty files, trailing whitespace, LF, CRLF, mixed endings and missing or repeated final newlines. Each case checks an unchanged save, an edit, undo, redo to a different path and a second save after reopening. Additional tests cover characters and line endings crossing the 4 KiB read boundary, invalid input, locked files and conflicting external writes. The window tests exercise Ctrl+S after Enter, paste and undo, plus both responses to the Windows-1252 conversion prompt.

## Launch and browse files

tkeditor opens maximized by default. The title bar shows the session's full working directory after the editor name, even on untitled tabs. Opening a file in a different folder leaves that directory unchanged. With no launch argument, the title shows the working directory inherited from the launcher.

Pass a directory to restore its open tabs. If there are no tabs to restore, tkeditor opens the searchable file list. Pass an existing file to restore its parent folder's session and focus that file, opening it if needed. The launch folder also determines the working directory for Open File, Global Search and local settings. Relative paths resolve from the launching shell. Quote paths containing spaces.

```powershell
.\tkeditor.exe .
.\tkeditor.exe c:/temp
.\tkeditor.exe "C:\My Projects"
.\tkeditor.exe README.md
.\tkeditor.exe "C:\My Projects\notes.txt"
```

With no argument, the editor opens an empty buffer and skips indexing. An invalid path or extra argument causes a startup error.

### Sessions

When you exit, tkeditor remembers the open tabs in strip order and which tab was active before any save prompts. Each launch folder has its own session under `%LOCALAPPDATA%\tkeditor\session-*.txt`. Closing all files clears the list on exit. Launching without a path leaves saved sessions alone.

Each file reopens from disk with the primary cursor at the start of its saved line. If the file has fewer lines now, the cursor lands on the last line. Older sessions without cursor lines open at the first line. Missing files are skipped, and untitled tabs alongside other tabs reopen blank. Save changes you want to keep when prompted. Sessions omit document contents, undo history, selections and extra cursors.

To open files by double-clicking in Windows Explorer, right-click a file, choose **Open with** and select **Choose another app**. Browse to the project root's `tkeditor.exe` and choose **Always** for that file type. Repeat for other extensions as needed.

## Settings

The settings filename is `.tkeditor` for both global and project settings.

Local settings require launching with a file or directory. If the launch directory contains the executable, Open Global Settings and Open Local Settings open the same file. If the requested file is missing, the editor displays a message and leaves the current document untouched. Neither command creates files.

### Keybindings

The command palette shows the internal name used in `.tkeditor` and the current shortcut. Edit the global file for all projects or the local file for one project. Save to apply the change immediately.

```txt
go_to_line: "CTRL+g";
save_as: "Ctrl+Shift+S";
insert_snippet: "Ctrl+L";
redo: "Ctrl+Y, Ctrl+Shift+Z";
delete_line: null;
cut: "Ctrl+X";
```

- Each entry replaces the command's previous shortcuts. Use `null` to unbind it, or separate two alternatives with a comma. Removing the entry restores the inherited binding.
- Local settings replace global bindings for the same command. Commands omitted from both files inherit the [embedded defaults](.tkeditor.example).
- Key names ignore case. Combine `Ctrl`, `Shift` and `Alt` in any order. Letters and digits require Ctrl or Alt. Other keys include `F1` through `F24`, arrow keys, `PageUp`, `PageDown`, `Home`, `End`, `Insert`, `Delete`, `Backspace`, `Enter`, `Tab`, `Escape`, `Space`, `NumpadPlus`, `NumpadMinus`, `NumpadMultiply`, `NumpadDivide`, `Plus`, `Minus`, `Comma`, `Period` and `Slash`.
- Hold the key assigned to `show_function_hints` to display hints. This command also accepts `Alt` alone. If you run it from the palette, press Escape to dismiss the hints.
- Remapping applies to named commands. Basic text movement, typing and dialog-specific controls retain their usual behavior unless a shortcut takes the key. If you unbind `command_palette`, edit `.tkeditor` directly to restore it.

#### Shortcut conflicts

Shortcuts assigned in the two settings files must be unique across commands and Python snippets. Both alternatives count. For example, if the global file binds `Ctrl+G` to `go_to_line`, put both lines below in the local file to give that shortcut to `find` in this workspace.

```txt
go_to_line: null;
find: "Ctrl+G";
```

The editor highlights both conflicting lines, even across files. The message names the global owner and shows how to free the shortcut. Saving either file rechecks the conflict. Until it is resolved, the editor keeps the last valid settings for the rejected file.

If a conflict already exists at launch, a warning identifies the skipped file and line numbers. A duplicate within one file skips that file. A conflict between files skips the local file and keeps the global settings. The editor still opens the workspace, and you can correct the settings without restarting.

### Tab width

Set the number of columns each tab occupies in `.tkeditor` beside the executable or in the launch directory. Use an unquoted key and a whole number from 1 to 31. The default is 4. The upper limit keeps column positions within the editor's integer range for maximum-length lines.

```text
indentation_display_size: 4;
```

Each tab always occupies the configured width, even after spaces or text. Each space occupies one column. At width 4, two spaces followed by one tab occupy six columns. Space-only indentation stays unchanged. Changing this setting affects rendering, caret movement, selection and mouse positioning without rewriting the document.

The launch directory's value overrides the global value. Remove the local setting to inherit the global width. Changes reload on save, just like color rules.

### Vertical scrolling

Set `scroll_offset` in `.tkeditor` to a number from 0.0 to 1.0. Changes reload on save. A launch directory setting overrides the global value, including when set to zero.

```text
scroll_offset: 0.5;
```

At 0.0 (the default), scrolling starts when the caret would leave the window. At 0.5, the caret can move through the middle half of the window before scrolling starts. At 1.0, the active line stays centered, with blank space above or below the file when needed. The mouse wheel still lets you look away until you move the caret or edit text.

### Cursor and scroll animation

Set animation durations in seconds in the global or local `.tkeditor` file. Cursor and scroll smoothness default to zero for instant movement. A local zero disables a global animation. Changes reload on save.

```text
cursor_smoothness: 0.5;
cursor_trail_duration: 0.2;
scroll_smoothness: 0.15;
```

In this example the document caret takes half a second to reach its new position, and vertical scrolling takes 0.15 seconds. Each new movement starts from the current visual position. Typing, selections and navigation take effect immediately. Switching tabs snaps to the saved view.

Document and dialog cursors share the same four-pixel width, color, blinking, and movement. When `cursor_smoothness` is greater than zero, each moving caret leaves a trail that fades over `cursor_trail_duration` seconds (default 0.2). Set `cursor_trail_duration: 0;` to disable the trail while keeping smooth movement. The trail rounds bends between sampled positions and covers the full caret height during vertical movement. Adjacent sections share edges through turns, and the shader antialiases the outline while keeping text pixel-aligned. The trail stays connected during large jumps such as Page Down. Scrolling alone creates no trail.

Typing past the right edge keeps the trail moving with the text in both documents and single-line inputs. The editor tracks caret positions in document columns and applies the horizontal scroll offset when drawing.

### Text colors

These are the default document colors. Values use `0xRRGGBB` and reload when you save the settings file. Omit a local setting to inherit the global value or use `null` to restore the built-in default.

```text
foreground_color: 0xE0E5ED;
background_color: 0x13161C;
cursor_color: 0x76D8E8;
```

The foreground and background also apply to search previews. Editor dialogs derive their panels, inputs, labels, and highlights from these colors. The default pair preserves the original dialog palette. The renderer automatically uses separate antialiasing masks for light and dark backgrounds so changing themes preserves the font's stroke weight. A custom cursor color also colors the cursor trail.

Set built-in string and comment colors in either settings file. These colors take priority over regex matches within the corresponding text. A local value overrides the global value, and `null` uses `foreground_color`.

```text
string: 0xCE9178;
comment: 0x00CC00;
extend_comments: true;
```

By default, the editor draws a space and a row of hyphens after a comment that ends the line, up to the right edge of the editor or search preview. These marks use the comment color and never enter the document, selection, clipboard, or saved file. Set `extend_comments: false;` to hide them.

In `.txt` and `.md` files, the editor skips string and comment detection, including visual comment extensions. Apostrophes and URLs stay plain unless a regex rule colors them. Toggle Line Comment still adds and removes `//`.

For other files, the editor recognizes single and double quotes and backslash escapes. Comment markers inside quotes stay part of the string, and quotes inside comments stay part of the comment. The editor uses the filename of each open or previewed file and updates the syntax after Save As.

| Files | Line comments | Block comments |
| --- | --- | --- |
| C, C++, JavaScript, other slash-style languages, unknown extensions and untitled buffers | `//` | `/* ... */` |
| Python, Ruby, Perl, R, Julia, shell scripts, PowerShell, YAML, TOML, CMake, Makefiles, Dockerfile, .tkeditor and other hash-style files | `#` | |
| SQL | `--` | `/* ... */` |
| Lua and Haskell | `--` | |

This is a lightweight highlighter. Only block comments span lines. It does not parse language-specific raw strings, triple quotes or nested comments.

You can share **`tkeditor.exe` by itself**. On startup, if `.tkeditor` is missing beside the executable, tkeditor creates it from the embedded `.tkeditor.example` template and loads it immediately. Only the global file is created automatically. If the folder is read-only, tkeditor shows a warning and continues running. Existing settings, including an intentionally empty file, survive launches and rebuilds.

Edit the global `.tkeditor` to customize the defaults. This example rule colors both sequences red.

```text
"return|break": 0xFF0000;
```

For project overrides, put another **`.tkeditor` in the launch directory**. For example, running `tkeditor C:\work` loads `C:\work\.tkeditor` after the global rules. This example keeps `return` red, restores the normal color for `break`, and colors whole-word occurrences of `while` and `for` blue.

```text
# Project overrides
"break": null;
"\b(while|for)\b": 0x59BFFF;
```

- Use UTF-8, one quoted ICU regular expression per line, a colon, a six-digit `0xRRGGBB` color or `null`, and a semicolon. Blank lines and lines beginning with `#` are ignored. Write regex backslashes directly.
- Patterns match case-sensitively by default, individually on each line. Use `(?i)` for case-insensitive matching. The entire match receives the color. Bare `return` also matches inside `returning`. Use `\breturn\b` to restrict it to a word.
- Later matches win where they overlap. Local rules apply last, even if their regex differs from the global one. `null` restores `foreground_color` for the matched characters. Omit a local rule to inherit global colors.
- Only the directory supplied at launch provides project settings. Opening a nested file leaves that directory unchanged. With no directory argument only global rules apply. If both files have the same path the editor reads it once.
- Save changes to reload settings, even while the editor is unfocused. A background thread uses `ReadDirectoryChangesW` to watch both settings directories. If a writer still holds the file open for writing, the editor keeps the previous settings and retries every 100 ms until it can read the file. If directory notifications are unavailable, it checks for changes and retries the watch once per second.
- If a settings file is invalid, the editor keeps its last valid rules, highlights the first offending line in soft red in that file and shows a warning in the title bar. Fix and save the file to clear the highlight. Deleting or emptying a settings file removes that layer.
- The renderer applies regexes to visible lines and stores colors only for visible text. For multiline comments it caches one byte of state per line and invalidates the cache from the edited line onward. ICU matching has time and stack limits, so overly expensive patterns may stop matching partway through a line. Coloring never changes the saved document.

### Snippets

The global settings template includes the `fori` snippet.

Define a snippet in either `.tkeditor` using a quoted key beginning with `snippet_`. The picker displays the rest of the name. A project definition replaces a global snippet of the same name. The picker updates when settings reload.

```text
"snippet_fori": """
for(int $1 = 0; $1 < $2; $1 += 1) {
	$0
}
"""
```

Put the closing triple quotes on their own line. A trailing semicolon is optional. Write the body directly, including any code quotes and indentation. The line containing `$0` above starts with one tab. Extra quotes around it would become part of the inserted code. The editor uses the document's line endings and adds the insertion line's indentation to each subsequent line. Inserting replaces the selection as one undoable edit.

- Type `i` at the first stop to fill all three `$1` positions. Matching underlines show linked fields. Press Tab, type `count` at `$2`, then press Tab to reach `$0` inside the loop.
- Tab visits positive numbers in ascending order. Shift+Tab goes back and selects the previous value. Each edit updates every occurrence of the active number in one undo step.
- `$0` marks the final caret position and ends navigation. If omitted, the caret finishes at the end of the snippet. Use `$$` for a literal dollar sign.
- Escape, moving outside the active field, or undo/redo ends linked editing. Escape keeps the inserted text. This format supports numbered stops, without VS Code variables, transforms or default-value syntax.

### Python snippets

Define scripts in either `.tkeditor` using the `python_` prefix and the same triple quotes as text snippets. Saving the settings reloads the picker and shortcuts. A local definition replaces the global script of the same name, including its shortcut.

```text
"python_Uppercase selection": """
# hotkey: Ctrl+Shift+U
insert(selection.upper(), select=True)
"""

"python_Evaluate selection": """
if selection:
    insert(eval(selection), select=True)
"""

"python_Insert location": """
insert(f"{file_name or 'Untitled'} ({line_number} of {line_count})")
"""

"python_Open Notepad": """
import subprocess
subprocess.Popen(["notepad.exe"])
"""
```

**Only run trusted scripts and evaluate trusted expressions.** Python runs with your permissions and can launch programs, read files and change them. The editor asks before running a project script, even from a shortcut. Selecting `1+1` and running **Evaluate selection** replaces it with a selected `2`. Python's `eval` can also execute arbitrary code.

The optional first line `# hotkey: Ctrl+Shift+U` binds a shortcut while the document has focus. Use a single shortcut in the [keybinding format](#keybindings). Script hotkeys follow the same [conflict rules](#shortcut-conflicts) as command shortcuts.

Each run receives a snapshot of the current document.

| Python value | Meaning |
| --- | --- |
| `selection` | Text selected by the primary cursor, or an empty string |
| `text` | Entire buffer including unsaved edits and original line endings |
| `selection_start`, `selection_end`, `cursor` | Zero-based Python string offsets. `text[selection_start:selection_end]` equals `selection` |
| `file_path`, `file_name` | Absolute path and filename, both empty for an untitled document |
| `current_line`, `lines` | The caret's line and a list of all lines without line endings |
| `line_number`, `line_count`, `column` | One-based line number, total lines including a trailing empty line, and one-based character column. A tab counts as one character |

Call `insert(value, select=False)` once to replace the primary selection or insert at the caret. Values are converted to strings. Passing `select=True` selects the inserted text. The edit follows the document's newline convention, returns to one cursor and takes one undo step. Saving remains manual. Omitting `insert` leaves the document alone.

Python 3 must be available on PATH through `python.exe`, `py.exe` or `python3.exe`. The editor reports missing Python and script errors. When global settings contain Python snippets, the editor starts the interpreter in the background on launch. Otherwise it starts on first use. Snippets run only when invoked.

The editor reuses one Python process in isolated mode (`-I`) and exchanges text through pipes. Each run starts in the editor's working directory with fresh script variables. Imported modules and process-wide changes can persist between runs. Restart the editor for a fresh interpreter. If Python exits unexpectedly, the next invocation starts it again.

One snippet runs at a time. Output from `print` doesn't edit the document. An exception discards the pending edit. If you switch documents, change the text or selection, or open a palette before the result arrives, the editor skips the edit.

## Line bookmarks

A gold marker appears beside each bookmarked line number. Next Bookmark reopens closed files as needed and wraps after the last bookmark. Neither bookmark command changes the document or clipboard.

Bookmarks move with their lines when you insert or remove lines above them, including through undo and redo. Merging marked lines leaves one bookmark. When a file changes outside the editor, tkeditor looks for the nearest line matching the saved text fingerprint. If the text changed too, it falls back to the saved line number, clamped to the file.

Each launch directory has a separate bookmark file under `%LOCALAPPDATA%\tkeditor\bookmarks-*.txt`. Launching with a file uses its parent directory. Only named files persist across sessions. With no launch path, bookmarks last for the current session.

## Files, navigation and search

### Tabs

Opening a file adds a tab or activates the existing tab for that full path. The active tab has a blue background and a cyan stripe along the top. Missing files keep a red background. The first file replaces the untouched startup buffer. Each tab keeps its edits, undo history, selections, cursors, snippet stops and scroll position. Global Search, Find and Replace, and All Files symbol searches include unsaved edits in indexed files across tabs.

Ctrl+Shift+T (`reopen_closed_file`) reopens files from disk in reverse order of closing during this session. Closing a.txt and then b.txt reopens b.txt first. Opening a file manually removes it from this history. Untitled buffers and missing files are skipped. Discarded edits stay discarded.

Scroll the mouse wheel over the tab strip to cycle through tabs. Navigation wraps at both ends.

Hold Ctrl and press Tab to show open tabs in order of most recent use, with the current tab last. Each row shows the filename followed by the folder path in a muted color, without a trailing backslash. Long paths are shortened from the left to keep the nearest folders visible.

The first press highlights the previous tab. Keep holding Ctrl and press Tab or Down to move down, or Shift+Tab or Up to move up. Both directions wrap. Starting with Ctrl+Shift+Tab highlights the least recently visited other tab.

Release Ctrl to switch to the highlighted tab. Press Esc or switch to another window to cancel. Moving the highlight leaves the visit order and tab strip unchanged.

A red tab means the file is missing from disk. Its contents stay in memory, and the tab returns to its normal color when the file is restored or saved. A dot independently marks unsaved edits. Clicking anywhere on a tab, including the dot, selects it. Closing the last tab leaves an empty buffer. Closing a modified tab lets you save, discard or cancel. Exiting checks every modified tab.

**Switch Between Header and Source** checks extensions in this order. If neither file exists, the current tab stays active.

| Current file | First choice | Second choice |
| --- | --- | --- |
| `.cpp` | `.hpp` | `.h` |
| `.c` | `.h` | `.hpp` |
| `.h` | `.c` | `.cpp` |
| `.hpp` | `.cpp` | `.c` |

Go to Line (Ctrl+G) previews the requested line and surrounding text as you type, including unsaved edits. The preview centers and highlights the destination. Enter jumps to the start of that line. Invalid numbers hide the preview and keep the input open for correction. Escape cancels without changing the caret, selection or scroll position.

### Open File

With a launch directory, an empty query lists files most recently opened in this editor first, followed by unopened files in alphabetical order. Clearing the query restores this order. Without a launch directory, Open File uses the Windows file dialog.

Successful opens from either the palette or the Windows dialog update the history. Saving, previewing search results and opening a file in another program leave the order unchanged. History persists across restarts in `%LOCALAPPDATA%\tkeditor\recent.bin`. Delete that file to clear it. Tracking begins with this version.

Matching ignores case and accepts either slash direction. Letters can be separated, so `rdm` finds `README.md`. Exact names and filename prefixes rank above other consecutive matches, followed by matches with gaps. Matching letters are highlighted.

Open File scans filenames synchronously each time it opens, so large directory trees can delay it. It skips directory junctions and directory symlinks to prevent loops. A partial index hint means some paths were inaccessible or too long. Closing the palette releases the index.

Tests cover argument parsing, quoted folders with spaces, empty directories, palette shortcuts, command execution, fuzzy ranking, dismissal and opening nested Unicode paths by keyboard and mouse. Single-line editing tests use a private clipboard buffer to avoid changing the system clipboard.

### Dialog controls

The editor's input fields share the document's editing controls. In these fields, the Delete Line shortcut cuts the selection. Each field has its own temporary selection and undo history. Closing it discards that history and leaves the document's editing history intact.

Fields accept one line of up to 259 UTF-16 code units. Enter confirms the input. Tab inserts nothing. Pasting stops at the first tab, line break or other control character. These shortcuts apply to the editor's own fields. Native Windows file dialogs use Windows controls.

The search input stays fixed as the results list grows or shrinks below it. Use Up, Down, Page Up, Page Down or the mouse wheel to move through results. **Ctrl+Home** selects the first result and **Ctrl+End** selects the last. **Home** and **End** move to the start and end of the input. Hold Shift to select text. When there are no results, Ctrl+Home and Ctrl+End also move within the input. Press Enter or click a row to run it. Escape or a click outside the palette dismisses it without changing the document.

When results extend beyond the visible list, a slim scrollbar appears on the right in the command palette, Open File, Insert Snippet and Global Search. Its position shows how far through the list you are. Its length reflects the fraction of results in view. The bar is a visual indicator only.

Across all searchable lists, matches with gaps appear dimmer. Consecutive matches stay bright regardless of capitalization. Empty queries and regex searches keep the normal brightness.

### Find in the current document

Editing the query, browsing history and changing options update the count of non-overlapping matches without moving the caret, selection or viewport. Press **Enter** to select the first match starting on the caret's line or below it. The entire current line counts, including text before the caret. If no match starts on that line or below, Find wraps to the first match in the file. An invalid expression or a search with no results leaves it open with a message.

Find Next and Find Previous wrap around the file. The editor selects the match and centers its starting line vertically where possible. A zero-width regex match places the caret at the matching position. With no submitted search yet, F3 opens Find.

The top right of the tab bar shows the selected match and total, such as `2/10`. F3 and Shift+F3 update the counter. Esc hides it. Changing the selection or editing the document also clears it.

Click an option or use its shortcut. All three are off by default.

| Option | Key | Effect |
| --- | --- | --- |
| Match case | F2 | Distinguishes `Foo` from `foo` |
| Whole word | F4 | Excludes `foo` in `foobar` and uses the same word characters as Ctrl+Left/Right |
| Regex | F5 | Interprets the query as an ICU regular expression with multiline anchors |

**Up** and **Down** cycle through submitted queries. Reopening Find selects the last query for easy replacement. The query and history stay in memory for this session only. The three options persist in `%LOCALAPPDATA%\tkeditor\preferences.ini`. F3 uses the last submitted options until Enter starts another search.

### Find and Replace

**Ctrl+H** opens two fields. Enter the search above and the replacement below. **Tab**, **Shift+Tab**, or a click switches fields. The live count uses Find's case, whole-word, and regex options without moving the document cursor. The replacement is literal even in regex mode. Leave it empty to delete matches.

Each search starts in **This file**. Press **F6** or click the scope button to switch to **All files**. The workspace search includes unsaved edits in indexed tabs and follows the search exclusions.

Press **Enter** to start review using the same current-line rule as Find. In All Files mode, review starts in the active file if it has matches, otherwise at the first workspace match. A reminder appears in the tab bar. **Up** and **Down** visit the previous and next remaining matches, wrapping across files. **Enter** replaces the selection and advances. Replaced text is excluded from this review. **Esc** stops early and keeps the edits. Review also ends after the last replacement or if you change the document selection yourself.

The counter beside the review shortcuts counts only remaining matches across the selected files. Replacing the first of ten matches changes `1/10` to `1/9`. Replacing the last match wraps to the first remaining match.

Each replacement is one undo step in its tab. Save each changed file when ready. The command name for remapping is `find_replace`.

### Cursor history

Cursor history tracks the primary caret. History lasts for the current session and is independent of text undo and redo.

Each change of line or file adds one stop, including clicks, tab switches, edits, and jumps from Find, Global Search, Go to Symbol and Go to Definition. Moving within a line updates that stop's column. After going back, moving to another line or file replaces the forward history. Moving horizontally keeps it.

Navigation restores a single caret, reopening closed files when possible. It skips missing files and closed untitled tabs. Positions use saved line numbers and character offsets, clamped to the current text if it has become shorter.

### Go to Definition

The identifier at the caret takes priority, including when the caret is immediately after its last character. If there is no identifier there, the editor checks the mouse pointer. Names are case-sensitive and include underscores.

The editor checks the current buffer, then unsaved C/C++ tabs, then C/C++ source and header files in the launch directory and its subdirectories. Without a launch directory it checks the current buffer and other open C/C++ files. It centers the first likely definition and reuses an existing tab when possible. A missing match leaves the caret in place.

The built-in scanner recognizes function bodies with arbitrary prefixes, structs, classes, enums, unions and common global variable declarations. It skips comments, quoted text and preprocessor lines. It does not expand macros, resolve overloads or distinguish same-named symbols by scope.

### Function argument hints

Function hints appear in muted teal. For example, the call `fbo_add_color(&fbo, GL_RGBA16F, GL_LINEAR, false);` appears as

```cpp
fbo_add_color(s_fbo* fbo: &fbo, u32 internal_format: GL_RGBA16F, u32 filtering: GL_LINEAR, b8 wrap: false);
```

Labels are visual only. Clicking a label places the caret at the start of its argument. Selections, edits, clipboard contents and saved files use the original text. While the background lookup refreshes, unchanged and duplicated lines keep their labels. Edited lines get fresh labels when the lookup finishes.

An empty call such as `fbo_add_color()` shows the full parameter list. As you type, supplied arguments keep their labels and the remaining parameters appear after the caret when it is at the end of the argument list. You can also hold Alt right after typing `(` or a comma. Until you type the closing parenthesis, the scanner uses the opening line.

Hints use the same source files and scanner as Go to Definition. They match the function name and prefer an exact argument count, then the shortest signature with room for all arguments (up to 128). A trailing comma reserves another argument. For equal counts, definitions take priority over prototypes. Overloads with the same argument count can be ambiguous.

### Go to Symbol

Define symbols in either `.tkeditor` with one ICU regular expression per line. For example, these rules list `struct Point` and `enum Color` by their full matched text.

```text
add_symbol: "\bstruct\s+\w+";
add_symbol: "\benum\s+\w+";
```

Use `\w+` to match a whole identifier. To list only the name in declarations like `struct Point`, use `add_symbol: "(?<=\bstruct )\w+";`. Rules run on each line, so they can also match references or comments. Global and local rules combine and reload on save. Empty matches are ignored and identical spans appear once.

The dialog starts in **Current file** mode, including unsaved edits and untitled buffers. Press **F2** or click the scope label to switch to **All files** in the launch directory and its subdirectories. The editor remembers the scope in `%LOCALAPPDATA%\tkeditor\preferences.ini` across launches. All files requires launching with a file or directory.

An empty query lists all symbols in file and line order. Typing filters the symbol text without rescanning files. As in Global Search, consecutive matches rank ahead of matches with gaps. Among consecutive matches, whole words rank above prefixes and suffixes, followed by matches inside a word. Underscores separate words, so `end` ranks `end_profiler_block` above `blend` and `render`.

Use the arrow keys to preview a result, **Enter** to jump to the beginning of the symbol, and **Escape** to cancel.

Go to Symbol remembers its query and selection for the current session independently of Global Search. Reopening selects the query text so typing replaces it. The editor restores the symbol by name, file, line and character offset. If it disappeared, the editor walks backward through the previous result order to find the nearest surviving symbol. If none remain, it selects the first result.

### Excluding folders and files from search

Add one rule per name to the global or local `.tkeditor`. Both lists apply to **Global Search**. **Go to Symbol** and **Find and Replace** also use them in **All files** mode. Saving the settings refreshes an open search.

```text
add_blacklist_folder: "foo";
add_blacklist_folder: "bar";
add_blacklist_file: "foo\.cpp";
add_blacklist_file: "bar\.c";
add_blacklist_file: ".*\.bat";
add_blacklist_file: ".*\.(obj|pdb)";
```

Rules match the entire name at any depth, ignoring case. Folder names are literal and skip the entire subtree.

Every `add_blacklist_file` value is an ICU regular expression. Escape literal dots with `\.`. For example, `\.tags` matches only `.tags`, while `.tags` also matches `xtags`. Write backslashes directly. For example, `.*\.bat` matches `build.bat` and `MAKE.BAT` while keeping `build.bat.bak`. To match a literal filename containing regex characters, quote it with `\Q` and `\E`, as in `add_blacklist_file: "\Qcopy (1).cpp\E";`. An invalid pattern leaves the last valid settings active.

Excluded files remain available through Open File, Find, current-file Go to Symbol, Go to Definition and function argument hints.

### Quick Swap

Add a line to either `.tkeditor` for each group of two or more values.

```text
add_swap: "x|y|z";
add_swap: "true|false";
```

With the caret after the `x` in `ax`, press **Ctrl+Q** repeatedly to get `ay`, then `az`, then `ax` again. Quick Swap uses the longest configured value touching the caret, even inside a larger word. Ties favor the leftmost match. With a selection, the entire selection must match and the replacement stays selected. Matching is case-sensitive, and spaces inside the quotes are significant.

Local groups take priority over global groups. Within a file, later groups take priority. Unmatched text stays unchanged. All cursors swap in one undo step. Remap the command with `quick_swap: "Ctrl+Q";`.

### Global Search

The centered search dialog uses roughly 90% of the window's width and height. The results list and preview share the space below the input about equally and resize with the window.

Global Search covers the same directory tree as Open File. Reopening a saved query or switching modes starts the background scan immediately. Typing waits for a 40 ms pause to group consecutive edits. The worker notifies the window as soon as the results are ready.

- **Fuzzy** is the default. Letters match in order on one line, ignoring case. Consecutive matches rank first, with bonuses for word boundaries and exact case. For example, `getid` finds both `getId` and `get_user_id`.
- **F2** or a click on the mode label switches between fuzzy and ICU regex search. Regex runs on each line and is case-sensitive by default. Try `(?i)\b(todo|fixme)\b` to find either word in any case. Whole-line regex matches rank first.

Each non-overlapping occurrence has its own row showing the relative path, line and display column, both numbered from 1. Use arrow keys, Page Up/Down, the mouse wheel or a click to select a result. The preview centers its line and highlights the match. **Enter** opens the file at the start of the match. **Escape** cancels the search.

Global Search remembers the query, fuzzy or regex mode, and selected occurrence for the current editor session. Reopening selects the query text so typing replaces it. The editor rescans the directory and restores the occurrence by relative path, line and character offset. If it disappeared, the editor walks backward through the previous ranking to find the nearest surviving earlier result. If none remain, it selects the first new result. Pressing Enter during the scan opens the restored selection when ready.

Each search enumerates the directory again. Up to four threads scan files in parallel. The loader checks the first 4 KiB for NUL bytes so it can reject most binary files without reading them in full. Search keeps up to 64 MiB of decoded text and line indexes in memory for reuse across queries and previews. File metadata and result lists use additional memory. Files outside the cache budget are still searched.

The cache uses the relative path, file size and last write time to detect changes. An external edit that preserves both size and timestamp can leave stale results until the editor restarts. The active document always uses its current contents.

The skipped count includes inaccessible paths, unsupported files such as binary data, and files where regex execution exceeded its limits. Tests cover parallel ranking, cache refresh, repeated occurrences, regex errors, cancellation, previews, unsaved edits and jumping to a match after tabs and Unicode characters.

## Editing controls

The font size range is 6–48 points. Each launch starts at 13 points. The window title shows the size, such as `[14 pt]`, only when it differs from the default.

The main window suppresses the Windows system menu, including Alt followed by Down, Alt+Space, clicks on the title-bar icon and title-bar right-clicks. The Exit shortcut and standard window buttons still work.

Ctrl shortcuts run without inserting control characters. Ctrl+I and Ctrl+M no longer act as Tab or Enter in the document, snippet fields or dialogs. Ctrl+Alt remains available for AltGr text input.

Line numbers default to `show_line_numbers: true;`. Set `show_line_numbers: false;` in the global or local `.tkeditor` file to hide them in the editor and search previews. A narrow margin remains for bookmarks. Changes take effect on save.

The left gutter shows line numbers starting at 1, including blank lines. It highlights the caret's line, stays fixed during horizontal scrolling and widens as the document grows.

### Pinned function header

Press Ctrl+J (`go_to_function_start`) to jump to the same position as clicking the header, even when the declaration is visible or the header is disabled. At the declaration's first nonblank character, Ctrl+J jumps to the matching closing brace. If the function has no matching closing brace or the editor finds no enclosing function, the caret stays in place.

When the primary caret is inside a function and its declaration scrolls above the viewport, tkeditor shows the signature in the accent color at the top of the editor. Click it to jump to the declaration. Set `show_function_header: false;` in the global or local `.tkeditor` file to hide it. The default is `true`.

The editor looks back through enclosing indentation levels for a name and a parameter list followed by `{` or `:`. A declaration with a return type or keyword takes priority over nested blocks like `for_enum(i, Kind) {`. If all candidates have bare names, the outermost one wins. The editor handles braces on the next line and folds multiline parameters onto one display row. This heuristic can miss unusual declarations or inconsistently indented bodies. It skips `.txt` and `.md` files.

### Matching braces

Put the primary caret immediately before or after `{` or `}` to highlight both braces in the editor. When two braces touch, the one to the left takes priority. Matching ignores strings and comments in code and treats braces literally in `.txt` and `.md` files. Unmatched braces stay unchanged. Highlighting works even when closing brace labels are disabled.

### Closing brace labels

Set `closing_brace_min_lines: 10;` in the global or local `.tkeditor` file to show a muted label beside a closing brace when the two brace line numbers differ by **at least 10**. The default `0` disables labels. A local zero also disables a global setting.

For example, if line 2 reads `if(hello) {` and line 12 reads `}`, the editor displays `if(hello)` beside the closing brace. A standalone `{` uses the preceding nonblank line without trailing comments. If that line contains only a comment or ends in `;`, `{` or `}`, the scope gets no label.

Labels appear on lines containing only `}`, `};` or `},` and whitespace. Matching skips strings and comments. Labels stay out of the document and clipboard and are disabled in `.txt` and `.md` files.

### Selection highlights

Selecting text highlights other exact, case-sensitive matches in the current document, including matches inside longer words. Selecting `foo` highlights the first three letters of `foobar`. The highlight uses the configured foreground and background colors and adjusts for low contrast. With multiple cursors, the active selection supplies the search text. Highlighting leaves the selections and Find history unchanged.

### Multiple cursors

With one cursor and no selection, Ctrl+D first selects the word at the caret. For example, with occurrences 1 and 2 selected, Ctrl+K leaves 1 and 3 selected. Ctrl+D and Ctrl+K match literal text with the same capitalization, wrap at the end of the document and skip existing selections. If no unused match remains, the selection stays unchanged.

When adding a cursor above or below, the new cursor becomes active. Short lines use the nearest available position and keep the preferred visual column for the next press. At the file boundary, the shortcut does nothing.

Add Cursors to Line Ends includes blank and partially selected lines. A selection ending at column 1 leaves that final line out. With no selection, the cursor moves to the current line's end.

Typing, pasting, deleting, navigating and Shift selection apply at every cursor. Copy joins selections with line breaks. Paste inserts the same clipboard text at every cursor. Enter uses each line's own indentation. Overlapping selections merge. After Ctrl+D or Ctrl+K, the most recently selected match is active. Clicking in the document, selecting all, inserting a snippet or jumping to a location also returns to one cursor. Each multi-cursor edit takes one undo step. Undo restores all cursors and selections from before the edit. Redo restores their positions after the edit, including any merged cursors.

### Indentation and line edits

When any selection spans a line break, Tab adds one leading tab to each line touched by a selection or cursor, including blank lines. Otherwise Tab inserts a tab at each cursor or replaces each single-line selection. Active snippet stops take priority.

Shift+Tab (`unindent`) removes one leading tab per selected line or cursor line. Lines starting with spaces stay unchanged. For both indentation commands, a selection ending at the start of a line excludes that line. Shared lines change only once. One undo restores all affected lines, cursors and selections.

Ctrl+7 (`scope_up`) uses the full indentation of the current line, even when the caret is in leading whitespace. On an empty or whitespace-only line, it uses the deeper indentation of the nearest nonblank lines above and below. This lets you jump to the opening brace from a blank line just inside a block. Each press moves to the nearest less-indented nonblank line above, preserving the preferred column. If none exists, the caret stays put.

Ctrl+8 (`same_indent_up`) and Ctrl+9 (`same_indent_down`) use the line's indentation when the caret is in the text. Inside leading whitespace, only the indentation before the caret counts. Place the caret at column zero to jump between unindented lines.

Each cursor skips blank lines and lines indented more or less than the target. Tabs count at their configured display width. The jump preserves the preferred column and stops at the end of shorter lines. If no exact match exists, the cursor stays put.

Enter copies the current line's leading tabs and spaces exactly, including mixed indentation. Splitting inside the indentation copies only the whitespace before the caret. Undo removes the newline and its automatic indentation together.

Press Enter immediately after `{` to start a new line indented one extra tab. If the caret is between adjacent braces in `{}`, the closing brace also moves to its own line at the original indentation. Undo and redo treat the expansion as one edit.

Line moves, duplications, deletions and comment toggles include partially selected lines. If the selection ends at column 1, the last line stays untouched. With no selection, these commands use the caret's line. The selection follows the moved block or the new copy, retaining its direction. One undo restores the original lines, carets and selections.

Toggle Line Comment uses the same file type rules as syntax highlighting. If every targeted line starts with its comment marker after indentation, the command removes the marker and one optional space. Otherwise it adds `// `, `# ` or `-- ` after each line's indentation, including on blank lines. Each line is edited once, even when several cursors share it.

The default binding is `toggle_line_comment: "Ctrl+Slash";`. Press **Ctrl+/** on a US keyboard or **Ctrl+ç** on a Spanish keyboard. The settings parser accepts `Slash`, `ç` and `Ç` for the same Windows virtual key.

With multiple carets, overlapping line ranges are handled once. Adjacent ranges move together but duplicate separately. When moving, a group at the document boundary stays put while other groups can move. Bookmarks follow moved lines. Function hints stay active until you release Alt.

### Caret movement

On blank lines, Home moves to column 1. Shift+Home keeps the selection anchor fixed.

Word movement and deletion share the same boundaries. Unicode letters, digits and combining marks form words. Spaces and tabs form a separate group. Underscores, periods, other punctuation, symbols and line endings each count as one step. With a selection, either deletion shortcut deletes only the selected text.

Ctrl+Up and Ctrl+Down look at the adjacent line in the direction of travel. If it is blank, the caret skips all consecutive blank lines and lands on the first line of text. If it contains text, the caret skips consecutive text lines and lands on the first blank line. Spaces and tabs alone count as blank. If there is no destination, the caret moves to the start or end of the document. The caret remembers its preferred column across short lines.

### Saving and external changes

A leading asterisk in the title marks unsaved edits. Canceling a save or encountering a save error keeps the document open. In Save As, type the desired extension in the filename. A path already open in another tab cannot be overwritten with Save As.

Save and Save As remove trailing spaces and tabs from every line by default, including whitespace-only lines and the final line. Line endings stay intact. Set `trim_whitespace_on_save: false;` in the global or local `.tkeditor` to preserve trailing whitespace. One Undo restores all trimmed whitespace, even if writing the file failed.

The editor checks the active file's identity, size and last write time every 500 ms and when switching to its tab. With no unsaved edits, it automatically reloads external changes and keeps the primary selection at the same lines and columns where possible. Loading different text clears undo history, extra cursors and active snippet stops. If the file is temporarily unavailable or unreadable, the editor keeps the current text and retries.

With unsaved edits, the editor keeps your buffer and checks again when you save. If the file changed on disk, choose **Yes** to overwrite it with your edits, **No** to discard your edits and load the external version, or **Cancel** to leave both versions untouched. If another program deleted the file, saving asks whether to recreate it.

## Files and limits

- UTF-8 with or without a byte order mark. New documents use CRLF without a mark. Existing LF and CRLF endings are preserved, including mixed endings. Enter and paste follow the first newline in the file.
- When text without a byte order mark fails UTF-8 validation, the editor tries Windows-1252. It preserves that encoding on save and asks before switching to UTF-8 if an edit contains characters Windows-1252 cannot represent. Global Search and Go to Symbol use the same decoding rules.
- Malformed UTF-8 with a UTF-8 byte order mark, embedded NULs and standalone carriage returns are rejected. The document limit is 67,108,864 UTF-16 code units. Paths use Win32 MAX_PATH buffers and must leave room for a temporary suffix.
- Saving writes and flushes a sibling temporary file and renames it over the destination. After the rename, tkeditor updates the last-write time so tools watching only `FILE_NOTIFY_CHANGE_LAST_WRITE`, such as shader hot reloaders, receive the final filename. This requires directory write access. Replacement can change file metadata and break hard links.
- Background searches can finish reading the old file while a save replaces it. If Windows blocks replacement, tkeditor retries after 5, 10, 20, 40 and 80 ms, checking for external changes before each attempt. If the lock persists, your edits stay unsaved. Close the program holding the file and retry, or use Save As to save a copy.
- Directory watchers can block renames even when the file itself is free. On a sharing violation, tkeditor tries an exclusive write using Transactional NTFS (TxF). It checks the file version again and commits only after writing, trimming any old trailing bytes and flushing successfully. A failed write rolls back. This fallback requires transaction support and excludes hard-linked files and reparse points. If saving still fails, use Save As in another directory.
- Text uses one fixed-width cell per Unicode code point with a configurable width for tabs. The editor keeps CRLF and surrogate pairs together. Complex shaping, grapheme clusters, bidirectional layout and word wrap are outside this version. Some characters may be clipped or unavailable in the font.

## Implementation

The main loop processes input, samples animation positions using elapsed time and draws whenever the view changes or motion is active. It waits for messages and the DXGI frame latency handle together so input can arrive while a frame is pending. The swap chain allows one queued frame. Animation frames use `Present(1, 0)` for display synchronization. Single updates such as typing without animation use `Present(0, 0)`. When idle the loop sleeps until a message arrives. Moving carets blend their edges for fractional pixel positions. Text stays aligned to whole pixels.

The renderer clears each frame to an opaque background and preserves that opacity while blending glyphs. A failed resize, render target setup or vertex upload skips presentation. The editor retries on the next redraw or 500 ms document check. A new Direct3D failure code and client size go to the debugger through `OutputDebugStringW`. Persistent device loss may still require restarting the editor.

The hidden-window tests compare 32 frames across caret blinks, check that only the caret changes, exercise repeated typing and deletion, and force a failed resize followed by recovery. The loop test checks continued animation and idle sleep using the real DXGI frame event, simulating a visible display when DXGI reports the hidden window as occluded. These tests cannot measure visible frame pacing or detect a compositor glitch after presentation.

Use one tab per indentation level in C sources, headers, shaders and the build script.

- `tkeditor.c` owns the frame loop, view, input and commands. `WM_PAINT` requests a frame. The caret blink timer runs while focused.
- `snippets.h` expands the selected template, tracks numbered stops in document order and applies linked changes through the document's range replacement and undo code. Active stops are independent of settings reloads.
- `cursors.h` creates and merges ordered cursor ranges. Multi-cursor edits and linked snippets share the batch replacement code in `document.h`. Batch edits and line moves build the replacement directly in the undo record while the original text is still available. Undo stores the full span between the first and last edit, so edits across many lines can use more memory.
- `palette.h` defines the action list, ranking, result navigation and Direct3D overlay. Dialogs use antialiased rounded corners and a soft, translucent shadow. The active input field uses a separate `Document` with the shared editing handlers in `tkeditor.c`. Only visible results need match highlights.
- `find.h` handles matching, navigation, session history and persistent Find options. `replace.h` tracks the remaining matches during interactive replacement.
- `navigation.h` tracks cursor positions across tabs and reopens closed files by path.
- `hints.h` matches calls to function signatures and maps positions between the original text and the displayed labels. Carets, selections and snippet markers use the same display column calculation for a known row.
- `search.h` distributes files across background threads, caches decoded text and merges per-file matches by score. Equal scores retain path, line and character order. It also manages previews and jump destinations.
- `document.h` stores contiguous UTF-16 text and line start offsets. Binary search maps offsets to rows. Edits move the suffix and update affected offsets. This favors simple reads and fast appends. Edits near the start of large files and navigation along very long lines can be slow. Undo stores changed text and selection positions per operation until the document closes. A new edit discards redo history.
- `files.h` converts UTF-8 and Windows-1252 files to and from the editor's UTF-16 buffer. Open builds a replacement document before releasing the old one.
- `settings.h` loads global and project tab widths and compiles color rules using Windows ICU. File paths and timestamps stay separate from the compiled settings so a valid reload can replace a whole layer. Invalid edits update diagnostics while the previous rules stay active. Tests cover mixed indentation, precedence, resets, invalid edits, deletion, horizontal clipping and rendered color readback.
- `index.h` walks directories with Win32 file enumeration, stores relative paths in one UTF-16 buffer and sorts entries containing path offsets, sizes and last write times.
- `recent.h` stores absolute UTF-16 paths in most-recent-first order. The picker looks them up in the current directory index, so absent files never appear. The history contains no document contents.
- `render.h` and `text.hlsl` draw instanced quads for visible text, highlights and the caret. GDI rasterizes Consolas at the startup DPI into a single reusable bitmap on cache misses. Direct3D caches 1,023 glyphs and one solid mask in a 32 by 32 atlas. A fixed pixel size keeps the atlas simple and avoids an msdf-atlas-gen build dependency. Revisit distance fields if continuous zoom becomes a goal. The renderer requests feature level 11.0 and falls back to WARP software rendering.
- `tests.c` builds a separate console test executable using the same implementation.
