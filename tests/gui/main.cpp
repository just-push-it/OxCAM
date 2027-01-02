// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// oxcam-gui-test: the GUI checks. It runs the application's code (the oxcam_gui_lib library, the
// same as oxcam-gui) under these options, used by CTest (tests/gui/CMakeLists.txt) and for
// screenshots in reviews. None of this is in oxcam-gui.
//
//   --smoke-test <file>             open the file, render, and exit (0 on success)
//   --screenshot <png>              with --smoke-test: save the 3D view
//   --screenshot-window <png>       with --smoke-test: save the whole window (docks included)
//   --screenshot-open-notes <png>   with --smoke-test: save the "Check these operations" box the
//                                   file opened with (fails without one)
//   --screenshot-tools <png> <lib>  save the tool library dialog showing <lib>, then exit
//   --screenshot-sim <png>          with --smoke-test: simulate the first setup, save the 3D view
//   --sim-last-setup                with --screenshot-sim: simulate the last setup instead
//   --sim-resolution <mm>           with --screenshot-sim: the stock's ray spacing (default: the
//                                   panel's, Auto for a new user); not saved in the settings
//   --sim-position <op>:<move>      with --screenshot-sim: show this playback position (0-based op)
//   --sim-between <seconds>         with --sim-position <op>:0: show the machine this long into its
//                                   moves before the operation's first (DL-0099) and print them
//   --sim-play <seconds>            with --screenshot-sim: play from there for this long, pause,
//                                   print where playback got to (exit 8 when it did not move)
//   --sim-stop-on-collision         with --screenshot-sim: play from there to the end with Stop on
//                                   collision, pressing play at each stop, and check it stops at
//                                   every collision from there on in order, with all of a stop's
//                                   collisions selected in the list (exit 13 when not)
//   --sim-play-op-start             with --sim-position <op>:0 (op > 0): play from there and check
//                                   it starts at the operation's first move, as paused, with its
//                                   tool; then play into it from the operation before and check
//                                   the machine's moves between them show, with the last tool and
//                                   labelled (exit 15 when not)
//   --sim-keys                      with --sim-position: press the playback keys in the 3D view
//                                   (Right, Left, Up, Down, Space) and check where each one goes
//                                   (exit 14 when one does not)
//   --machine-part <name>=<0|1>     with --screenshot-sim: hide or show a machine part (repeat)
//   --sim-hide-machine              with --sim-position: hide the machine (saved in the settings:
//                                   use --settings-dir)
//   --sim-look <x,y,z>              with --screenshot-sim: look from this direction (view frame, Z
//                                   up) and fit the view to what it shows before the screenshot;
//                                   three numbers, not all zero (exit 2 otherwise)
//   --screenshot-closed-sim <png>   with --screenshot-sim: close the simulation, save the 3D view
//   --screenshot-sim-panel <png>    with --screenshot-sim: save the simulation panel, its dock
//                                   floated at the height of a panel docked alone
//   --screenshot-tool-libraries <png> <lib>...  save the Tool Library window (the libraries
//                                   beside the editor) listing <lib>..., the first one shown;
//                                   takes --select-tool, --new-tool and --show-holders too. Give
//                                   it a --settings-dir of its own: it lists the libraries there
//   --select-folder <path>          with --screenshot-tool-libraries: select the row of this
//                                   folder under the library shown; exit 5 when the editor does
//                                   not show the folder's tools then
//   --import-tools <json>           with --screenshot-tool-libraries: import this tool library
//                                   exported as JSON into the library shown, as the Import
//                                   button does (repeat for more files); the import report shows
//   --screenshot-import-report <png>  with --import-tools: save the import report too
//   --show-note <text>              with --import-tools: show the tool of the report's first
//                                   note whose tool has <text> in its name, as a double-click on
//                                   the note does; exit 5 when the editor does not show it then
//   --new-tool <type>               with --screenshot-tools: add a tool of this type first
//   --show-holders                  with --screenshot-tools: show the holders tab
//   --new-turning-holder <shank|boring|plain>  with --screenshot-tools: add a turning holder first
//   --press-enter                   with --screenshot-tools: press Enter in the tool's name,
//                                   exit 5 when that changes the tool list
//   --select-tool <n>               with --screenshot-tools: select tool number <n>
//   --tool-search <text>            with --screenshot-tools: filter the tool list by text
//   --tool-type <id>                with --screenshot-tools: filter by a family (milling,
//                                   hole_making, turning) or a tool type (e.g. drill)
//   --tool-diameter <min>:<max>     with --screenshot-tools: filter by diameter [mm], 0 = any
//   --check-holder-editor <dir>     drive the tool library's holder widgets, check the library,
//                                   save a screenshot of each step, then exit (HolderEditorCheck)
//   --check-tool-folders <dir> [<json>...]  drive the tool library window's Import and folders,
//                                   check the lists and the library, then exit (ToolFoldersCheck);
//                                   with files, import those and save screenshots instead
//   --check-tool-types <dir>        pick every entry of the tool library's lists of tool types,
//                                   check the order and what each does, save a picture of each
//                                   list, then exit (ToolTypesCheck)
//   --check-unit-fields             type values with units into fields: other units of the same
//                                   quantity convert, others are refused, focus selects the
//                                   number; then exit (UnitFieldsCheck)
//   --check-operation-defaults      saved operation defaults of an earlier version with the
//                                   machining boundary's side (#409); needs --settings-dir; with
//                                   --screenshot, saves the window's message; then exit
//                                   (OperationDefaultsCheck)
//   --check-formula-fields          drive a field with a formula: focused it shows the formula,
//                                   left the value; a formula or a number typed, '#' lists the
//                                   variables; then exit (FormulaFieldsCheck)
//   --screenshot-presets <png>      with --screenshot-tools: also save the cutting preset
//                                   editor of the first tool
//   --screenshot-holder-import <png> <step>  save the holder import dialog for <step>, then exit
//   --select-setup                  with --smoke-test: select the first setup before screenshots
//   --select-model <n|blank>        with --smoke-test: select the project's n-th model (from 0)
//                                   before screenshots; "blank" adds the first setup's prepared
//                                   stock as a model (its Add as a Model button) and selects it
//   --screenshot-properties <png>   with --smoke-test: save the Properties panel for what
//                                   --select-setup, --select-model or --select-operation chose
//                                   (after --panel-tab, --set-flag and --set-choice), its dock
//                                   floated at
//                                   --properties-size <w>x<h> (default 360x1100), then exit
//   --screenshot-placement <png>    with --smoke-test: place the first setup on its machine
//                                   (--place-work <x,y,z> clicks that WCS point of the work,
//                                   --place-on <x,y,z> that machine-zero point of the machine,
//                                   --place-box <k> the stock box's point k, x + 3 y + 9 z,
//                                   --place-drag drags the handle: 33 deg, 10 mm along X,
//                                   --place-mouse-drag <ring|arrow> drags it with the mouse,
//                                   --place-undo then Edit > Undo and Redo),
//                                   print, save the window, exit
//   --screenshot-tooltip <png>      with --select-operation: show the tooltip of the page's field
//                                   --tooltip-of <key|type>[=<item>] (a parameter, or the Type
//                                   list; with <item>, that item of the list), save it, exit
//   --set-choice <key>=<value>      with --select-operation: choose it in that parameter's list
//                                   (or in a list by its object name; by value or by text)
//   --expect-params <k[@tab],...>   with --select-operation: the page shows these parameters
//                                   (or widgets by object name), on that tab when given, and
//                                   not those of --expect-no-params; else exit 11
//   --expect-tabs <key,...>         with --expect-params: the page has exactly these tabs
//   --select-operation <n>          with --smoke-test: select operation n of the first setup
//   --reselect-test                 with --smoke-test: show the in-process stock of operation 0
//                                   at a new resolution, pick operation 1 and 0 again while it
//                                   is simulated, fail if the simulation starts over
//   --pick-test                     with --smoke-test: click the view centre, fail without a face
//   --stock-position-test           with --select-setup: the stock's position rows by shape and
//                                   size (reference and offset per axis), set from the left
//   --wheel-test                    with --select-setup: turn the wheel over a field of the setup
//                                   page, fail if it changes unfocused or not when focused
//   --wcs-pick-test                 with --select-setup: origin from a picked point, press Pick,
//                                   click the view centre from the top, fail unless the origin
//                                   is then on a face
//   --wcs-axis-test <x,y,z>         with --select-setup: WCS X and Z from picks, press X's Pick,
//                                   click that point (an edge) from the top, print WCS X
//   --wcs-flip-unpicked-test        with --select-setup: WCS X and Z from picks with none made,
//                                   then stock axes the same: fail unless Z's Flip is enabled,
//                                   reverses Z and Y and keeps X, and unflipped restores them
//                                   (#161)
//   --height-chip-test              with --smoke-test of the dome project: its 3D roughing's
//                                   heights as planes on the Heights tab, and a picked Bottom's
//                                   chip: highlight, clear in one undo step, missing (#195)
//                                   (with --screenshot: the view while it highlights)
//   --height-holes-test             with --smoke-test of the holes project: its Drill's and Tap's
//                                   heights from WCS zero as rings at each hole (#195)
//   --height-spindle-test           with --smoke-test of the bored project: its spindle Drill's
//                                   heights as rings at its generated cycle's heights (#195)
//   --trace-pick-test <x,y,z/...>   with --smoke-test: add a 2D trace, pick its edges at those
//                                   project points in the top view; fail unless one open chain
//   --select-adds-test <x,y,z/x,y,z>  with --smoke-test: add a 2D trace, select the edge at the
//                                   first point, press Select, then click the first, the
//                                   second, empty space, the second and the first again; fail
//                                   unless Select added nothing and deselected the edge (#437),
//                                   and each click added or removed one edge and left nothing
//                                   selected (#112)
//   --contour-settings-place-test <x,y,z>  with --smoke-test: add a 2D contour, make the edge
//                                   at the point an open contour and open its settings; fail
//                                   unless they open against the 3D view's left edge, inside it,
//                                   not modal, reopen where they were moved to while that is on a
//                                   screen, and close when the setup is selected (#149)
//   --open-contour-test <x,y,z/x,y,z/x,y,z>  with --smoke-test: add a 2D contour, press Select
//                                   and the pick bar's Open contour, click the edges at the
//                                   first point, the second (refused: no edges join it) and the
//                                   third, then Finish; fail unless they make one open contour
//                                   with a side choice and Extend start and end, drawn with its
//                                   side and direction (the other side moves it), and a
//                                   double-click or a Shift-click adds the second on its own
//                                   (#112, #117)
//   --open-contour-path-test <a/b/c/d>  with --smoke-test: add a 2D contour, press Select and
//                                   Open, click the edges at the points a and b (apart): the
//                                   edge between joins them; c and d (the two edges that could
//                                   join them) leave the chain as it is, the one that would close
//                                   it refused with a prompt; Finish adds one open contour of
//                                   three edges (#212)
//   --geometry-tab-test <x,y,z>:<png>  with --smoke-test: add a 2D contour and check its
//                                   Geometry tab's spacing at rest, picking (the edge at the
//                                   point, in Open) and with a start point; save the panel to
//                                   <png> and <png>_start.png (#142)
//   --hole-pick-test <x,y,z/z/n>    with --smoke-test: add a drilling operation, tick "Select all
//                                   holes of the same size" (and "Only on the same Z level" when
//                                   the middle is 1), pick the hole wall at that project point
//                                   in a view from +X -Y +Z; fail unless n holes are selected
//                                   and Remove takes one row (one hole) out of the list (#19)
//   --hover-test <png>              with --select-operation (a 2D contour): start picking its
//                                   geometry, hover an edge in the top view, save the 3D view
//   --screenshot-hub <png>          save the start hub, then exit
//   --hub-newer-release <version>   with --screenshot-hub: say that this release is out; exit 12
//                                   unless the hub shows it and this version's CHANGELOG.md
//   --screenshot-machines <png>     save the machine library dialog, then exit
//   --screenshot-workholding <png>  save the workholding library dialog, then exit
//   --workholding-folder <dir>      use <dir> as the workholding library for this run
//   --workholding-up-test <png>     a Y-up vise (--workholding-step): the wizard's up, the
//                                   editor's warning for up +X, up picked on the jaw tops
//   --limits-test                   with --smoke-test of the rotary project: set the wrapped
//                                   pocket's Front and Back limits on its Heights tab (DL-0108)
//   --orbit-test                    with --smoke-test of the rotary project and --select-setup:
//                                   left drags orbit as a turntable about the point under the
//                                   cursor and never roll the view, in a mill, a turned WCS, a
//                                   lathe and the simulation (#254); --screenshot-window saves a
//                                   drag with the centre's marker
//   --view-resize-test              with --smoke-test: resize the window while the view turns to
//                                   a standard view; the camera keeps the view's shape, and a
//                                   resize is followed by one more redraw (#584)
//   --setup-double-click-test       with --smoke-test of the rotary project and --select-setup:
//                                   double-click setups in the project tree (3-axis, turned WCS,
//                                   lathe, 4th axis), check each view is Alt+7's for it (#79)
//   --tree-organize-test            with --smoke-test of the rotary project: select several
//                                   toolpaths, drag them and a setup, copy, paste and delete
//                                   them in the project tree (#140); make a folder, drag
//                                   toolpaths into it, reorder it and post it from its menu (#194)
//   --pattern-folder-test <png>     with --smoke-test of the sample project: New Pattern Folder
//                                   from the setup's menu, drag Pocket into it, set a 3 × 2 grid
//                                   with instance 4 skipped on its page; the tree, the undo
//                                   steps, the time estimate (× 5) and the toolpath's copies,
//                                   saved as <png> (#220)
//   --tool-order-test               with --smoke-test of the sample project and --select-setup:
//                                   add T2 before T1; the project tree and the project tools
//                                   window list them by number (T1 first), the project keeps its
//                                   order, a header click and a new number re-sort the list (#86)
//   --isometric-side-test           with --smoke-test of the rotary project and --select-setup:
//                                   Alt+7 and Alt+8, a machine change and a double-click on a
//                                   front-right and a front-left machine (#80)
//   --turned-over-sim-test <png>    with --smoke-test of the rotary project and --select-setup:
//                                   simulate a facing turned over (A 180°), Alt+7 keeps the
//                                   machine upright and the view cube's top its top (#118)
//   --flipped-wcs-sim-test <png>    with --smoke-test of sample_project and --select-setup: a
//                                   setup's WCS Z the model's -Z; the simulation opens with the
//                                   machine upright and Machine fixed, Machine shown and closing
//                                   carry the camera with the view's frame (#152)
//   --toolpath-orient-test <prefix>  with --smoke-test of the rotary project and --select-setup:
//                                   a click on an operation in the tree never moves the view; a
//                                   double-click on a facing turned over (Tilt 180°) looks with
//                                   its tool axis up (#129, #448)
//   --workholding-axis-test         with --smoke-test of the rotary project, --select-setup and
//                                   --workholding-folder: a chuck facing WCS +X on the 4th axis
//   --fixture-hits-test             as --workholding-axis-test, then the wrapped pocket into the
//                                   chuck: its toolpath kept with its places (an error in the
//                                   tree, links in its page), a link shows the simulation there
//   --operation-orientation-test    with --smoke-test of the 3+2 plate project: Z ⟂ face turns the
//                                   first operation's tool axis only (its origin stays at the WCS
//                                   origin), a typed Tilt turns it, Reset orientation clears it
//   --keep-workholding-test <prefix>  with --smoke-test of the vise project: a second setup keeps
//                                   the first's vise, then moves it onto a 4th axis; saves
//                                   <prefix>_table.png and <prefix>.ocam
//   --page-width-test <dir>         with --smoke-test: every setup, operation and model page
//                                   (sections open, every tab) fits the Properties dock at the
//                                   default window size, no horizontal scroll bar (#85); with
//                                   a vise, a second setup keeping it too; setup pages saved
//   --wcs-turn-test <prefix>        with --smoke-test of the vise project and --select-setup:
//                                   place the setup by its WCS origin, turn the WCS by an X pick
//                                   on the part; the vise, the stock and the work on the machine
//                                   stay (#70); saves <prefix>_before.png and <prefix>_after.png
//   --fittings-folder <dir>         use <dir> as the turret block and centre library for this run
//   --height-pick-test              with --smoke-test of the dome project: choose "Picked face /
//                                   edge…" in its 3D roughing's Bottom height, Esc, choose it
//                                   again and pick a face from the top; then once more with the
//                                   face selected: it waits all the same (#89, #437)
//   --pick-hides-stock-test         with --smoke-test of the dome project: In-Process Stock on,
//                                   a height pick hides the stock while it waits; Esc, a pick or
//                                   another operation shows it again; an error alone does not
//                                   hide it (#150)
//   --pick-hides-toolpaths-test     with --smoke-test of the sample project: View > Toolpaths
//                                   "Selected Operation Only"; a geometry Select and a height
//                                   Pick hide every toolpath while they wait; Done, Esc and a
//                                   picked face show them again in the same mode (#196)
//   --pick-hides-all-stock-test <step>
//                                   with --smoke-test of the sample project: Show Stock on; a
//                                   geometry Select or a height Pick hides the in-process stock,
//                                   the stock box and a stock model imported from <step> while
//                                   it waits; Done and Esc show what was shown before; with
//                                   View > Stock Outline While Picking on, the box shows as its
//                                   outline while a pick waits (#225)
//   --screenshot-snippets <prefix>  with --smoke-test of the sample project: save the Snippet
//                                   Library and an insert's page (from the chip conveyor on
//                                   example) as <prefix>_library.png and <prefix>_insert.png
//   --inspection-test               with --smoke-test of hole_plate.step: an inspection plan,
//                                   a part recorded, undo, the PDF and CSV (InspectionCheck.cpp);
//                                   with --screenshot-window, pictures of the steps
//   --inspection-defaults-test      with --smoke-test of hole_plate.step and --settings-dir: a new
//                                   measurement's tolerance, the default for its type in
//                                   Preferences (#436); with --screenshot-window, pictures
//   --inspection-pick-test          with --smoke-test of hole_plate.step: one Pick takes a
//                                   measurement's features click by click, Esc stops it, and
//                                   the measurement shown is drawn as a dimension (#438)
//   --inspection-dimension-screenshots <prefix>  with --smoke-test of hole_plate.step: a
//                                   distance, a diameter, an angle and a hole's depth on the
//                                   inspection page, the window saved for each
//                                   (<prefix>_distance.png, ...), and the open type list
//   --insert-test                   with --smoke-test of the sample project: G-code inserts
//                                   (#247) added from the G-code menu and from a snippet of a
//                                   new library, shown in the tree and on their page, posted,
//                                   and updated from the library (InsertCheck)
//   --turning-spindle-test          with --smoke-test of a lathe project: each turning
//                                   operation's Cutting tab has Constant surface speed and the
//                                   Spindle limit under the cutting speed, or with it off the
//                                   Spindle speed with the cutting speed it gives, linked both
//                                   ways at the diameter shown and posted as G97 S; threading
//                                   the same without the choice; no other operation shows them
//                                   (#266, #291, TurningSpindleCheck)
//   --load-limit-test               with --smoke-test of a project with 3D roughing: Load limit
//                                   and Largest engagement show the preset's radial depth while
//                                   unset and follow each other when typed, the width saved; no
//                                   Radial depth on its Cutting tab (#440, LoadLimitCheck)
//   --project-variables-test <dir>  with --smoke-test of the sample project: Enter on a formula
//                                   with an unknown variable asks for it (Submit, Cancel, one at
//                                   a time, nothing on leaving the field), and the project's
//                                   list of variables; screenshots in <dir> when it is not ""
//                                   (#302, ProjectVariablesCheck)
//   --setup-sheet-test <dir>        with --smoke-test of the sample project and --settings-dir:
//                                   the built-in setup sheet written to <dir> as a PDF and as
//                                   HTML (#308) (SetupSheetCheck)
//   --in-process-no-box-test        with --smoke-test of the sample project: Show Stock and
//                                   In-Process on, the box is never drawn and an operation's
//                                   in-process stock shows only once it is fully computed:
//                                   opening, an earlier operation changed, leaving a simulation
//                                   (#238)
//   --in-process-background-test    with --smoke-test of the sample project: Show Stock and
//                                   In-Process on, nothing selected, the in-process stock is
//                                   computed in the background without a click, operation by
//                                   operation; selecting an operation does not restart it, and
//                                   once complete the last one's stock shows at once (#240)
//   --geometry-rows-test            with --smoke-test of the sample project: the rows selected in
//                                   an operation's geometry list stay highlighted in the view
//                                   after the click (#665) (GeometryRowsCheck). With
//                                   --screenshot-window <png>, saves the window with a row
//                                   clicked instead of checking
//   --pick-exit-test                with --smoke-test of the sample project: leaving the Geometry
//                                   tab or clicking the tree ends geometry picking as Done does;
//                                   a click outside the view clears its selection (#275)
//                                   (PickExitCheck). With --screenshot-window <png>, saves the
//                                   window at each state next to it instead of checking
//   --pick-waits-test               with --smoke-test of the sample project: with a face
//                                   selected in the view, an inspection feature's Pick, a
//                                   height's Pick and Geometry Select each clear the view's
//                                   selection and wait for a new pick (#437) (PickWaitsCheck).
//                                   With --screenshot-window <png>, saves the window at each
//                                   state next to it instead of checking
//   --tree-stock-test               with --smoke-test of the sample project: the project tree
//                                   shows how far each operation's in-process stock has got
//                                   (ready, computing, waiting) and the setup's progress during
//                                   a background run; after an edit only the operations it
//                                   changed go back (#251). With --screenshot-window <png>, the
//                                   window and the tree are saved next to it at each state
//   --model-eye-test <step>         with --smoke-test of the fixture project: the eye on a
//                                   model's line in the tree hides it in the 3D view and shows
//                                   it again (#570, ModelEyeCheck). With --screenshot-window
//                                   <png>, saves the window with the fixture hidden there
//   --tree-rename-test              with --smoke-test of the sample project: F2 edits a tree
//                                   item's name in its line; Enter or leaving it renames, Esc
//                                   does not (#322, TreeRenameCheck). With --screenshot-window
//                                   <png>, saves the tree with the editor open there
//   --library-holder-test <dir>     with --smoke-test of the sample project: a project tool takes
//                                   a holder from a tool library, "From library…" (#257)
//                                   (LibraryHolderCheck)
//   --edit-tool-test <dir>          with --smoke-test of the sample project: the button beside an
//                                   operation's Tool list (#552) (EditToolCheck)
//   --app-update-test <dir>         with --smoke-test of the sample project: updating from the app
//                                   (#384), with releases made and signed in <dir>
//   --app-update-real <dir>         with --smoke-test: install the signed installer in <dir>, on a
//                                   GitHub runner (AppUpdateCheck)
//   --copy-holders-test <dir>       with --smoke-test of the sample project: Copy to Project on a
//                                   library's Holders tab (#257), and its search (#320)
//                                   (CopyHoldersCheck)
//   --jaw-offset-test <png>         with --smoke-test of the chuck project and --select-setup: a
//                                   jaw set's stock set in past its stop, as far as the chuck lets
//                                   it (#265) (JawOffsetCheck)
//   --parallels-test <dir>          with --smoke-test of the holes project and --workholding-file
//                                   of a vise: parallels in the library and in a setup's window
//                                   (#557) (ParallelsCheck)
//   --soft-jaws-test <dir>          with --smoke-test of the holes project: soft jaws for a vise,
//                                   in the library and generated in a setup's window (#558)
//                                   (SoftJawsCheck)
//   --libraries-menu-test <dir>     with --smoke-test of the sample project: the Libraries menu,
//                                   which was Tools, and where its entries open (#257)
//                                   (LibrariesMenuCheck)
//   --file-open-test <dir>          with --smoke-test of the sample project: files the system asks
//                                   the running program to open (#590) (FileOpenCheck)
//   --unfinished-edits-test <dir>   with --smoke-test of the sample project: leaving the project
//                                   while a sketch or a placement is edited (#601)
//                                   (UnfinishedEditsCheck)
//   --help-menu-test <template>     with --smoke-test of the sample project: Help > Documentation
//                                   and Report a Bug (#384), against the bug form <template>;
//   --help-menu-screenshot <png>    saves the report's window too (HelpMenuCheck)
//   --posts-list-test <dir>         with --smoke-test of the sample project: Libraries > Posts
//   --post-copy-test <dir>          (#262), its list, copying, renaming, editing and deleting a
//   --post-rename-test <dir>        post, with post and machine libraries in <dir>
//   --post-edit-test <dir>          (PostsListCheck, PostCopyCheck, PostRenameCheck,
//   --post-delete-test <dir>        PostEditCheck, PostDeleteCheck)
//   --post-defaults-test <dir>      Libraries > Posts: your defaults for a post's options (#315),
//                                   saved from the manager, moved out of the settings; needs
//                                   --settings-dir (PostDefaultsCheck)
//   --lathe-block-fields-test <dir> the turret block editor's Tool shank choices, its driven
//                                   (live) holder field and the round example tool of a radial
//                                   milling unit (#278) (LatheBlockFieldsCheck)
//   --wrapped-pick-test             with --smoke-test of the barrel cam project: Closed picking
//                                   on a cylinder takes a groove rim's whole outline around the
//                                   rotary axis (#274) (WrappedPickCheck)
//   --menu-screenshot <png>         with --smoke-test and --menu-title <title> ("&Libraries"):
//                                   saves that menu, opened (MenuScreenshot)
//   --posts-screenshots <dir>       with --smoke-test of the sample project: pictures of
//                                   Libraries > Posts (#262) (PostsScreenshots)
//   --show-stock-test <step>        with --smoke-test of the dome project: View > Show Stock off
//                                   hides its box stock, and a stock model imported from <step>
//                                   above the part, so a height pick lands on the part; on shows
//                                   and picks it again; the setting is remembered (#163)
//   --stock-toggles-test <prefix>   with --smoke-test of the dome project: the Stock toggles are
//                                   Show, In-Process, Transparent (ribbon and View menu); Show
//                                   off draws no stock, In-Process on or not; Show on brings
//                                   the in-process stock back; saves <prefix>_off.png and
//                                   <prefix>_on.png when <prefix> is not empty (#179)
//   --turret-station-wrap-test      with --smoke-test of the turret project and --select-setup:
//                                   the turret window's station comes round past the last
//                                   station and below 1; a number out of range is refused (#47)
//   --machine <id>                  with --screenshot-machines: select this machine
//   --jog <axis>=<value>            with --screenshot-machines: put a preview axis there (repeat)
//   --show-model                    with --screenshot-machines: scroll to the machine model
//   --show-axes                     with --screenshot-machines: scroll to the axes
//   --select-part <name>            with --screenshot-machines: select a part (highlighted)
//   --isolate                       with --select-part: show only it in the preview
//   --pick-axis <axis>@<x>,<y>,<z>   with --screenshot-machines: pick a rotary axis on the round
//                                   face at a machine-zero point (clicking where it shows), print
//   --pick-gauge <x,y,z>;<x,y,z>    with --screenshot-machines: pick the spindle gauge point on a
//                                   round face then the seat face (machine zero), print
//   --machine-stands <up>,<front>   with --screenshot-machines: choose how the machine stands
//                                   (+Y,+Z), print how the preview stands before and after
//   --machine-unit <mm|in>          with --screenshot-machines: choose the machine's unit, switch
//                                   to the other and back; print whether the machine stayed the
//                                   same and what the fields show (exit 6 if it changed)
//   --machine-add-axis <axis>       with --screenshot-machines: add an axis named <axis>, choose
//                                   inches, print its limits (exit 7 unless -120 and 120 degrees
//                                   for a rotary axis, Continuous for A, B and C only)
//   --machine-continuous <axis>     with --screenshot-machines: untick a continuous rotary axis's
//                                   Continuous and tick it again; print its limits and the
//                                   machine after each (exit 7 unless they come and go, #328)
//   --maximized                     with --screenshot-machines: show the dialog maximized
//   --pick-preview                  with --screenshot-machines: click the preview's centre, print
//                                   the part selected; fail unless it is --select-part's
//   --screenshot-parts-import <png> <file>  save the machine parts import dialog for a STEP or
//                                   STL file (--merge-level <n>), then exit
//   --screenshot-preferences <png>  save the preferences dialog, then exit
//   --preferences-page <n>          with --screenshot-preferences: show page n (0-based)
//   --preferences-type <type>       with --screenshot-preferences: show this operation type's
//                                   defaults
//   --settings-dir <dir>            keep the settings in <dir> (INI), not the user's
//   --list-commands                 print the commands (id, shortcuts), then exit
//   --press-shortcut <key>          press a key three times, print the toolpath display, exit
//   --run-command <id>              with --smoke-test: run this command before screenshots
//   --toolpath-data-test <png>      with --select-operation: open Show Toolpath Data from the
//                                   operation's right-click menu, check it against the toolpath
//   --toolpath-data-expect <text>   with --toolpath-data-test: a move type that must be listed,
//                                   or "refused" for an operation generation refuses
//   --toolpath-data-long <png>      with --smoke-test: list a toolpath of 500000 moves
//   --workholding-tree-test <png>  with --workholding-folder <dir> holding copies of the test chuck
//                                 and vise: the library's list, jaw sets under the chucks they
//                                 fit (#556) (WorkholdingTreeCheck)
//   --workholding-units-test       with --workholding-folder <dir> holding copies of the test vise
//                                 and dovetail fixture: the library's lengths in the default unit,
//                                 none changed by opening it (#571) (WorkholdingUnitsCheck)
//   --workholding-editor-test <png>  with --workholding-step of a dovetail fixture with a pin:
//                                 the workholding editor's page for a kind of workholding
//   --wizard-dovetail-test <png>  with --workholding-step of a dovetail fixture with a pin: the
//                                 wizard's dovetail questions, Clear and the pin's slot
//   --dovetail-blank-test <prefix>  with --smoke-test of the dovetail project: the setup page's
//                                   prepared stock and its tenon, Add as a Model, then the
//                                   blank resized on the model's page (DL-0113); saves
//                                   <prefix>_setup.png and <prefix>_model.png; exit 16 when not
//   --model-stock-test <step>       with --smoke-test: import <step> as the first setup's stock
//                                   (setup page), turn it and offset it from the part (model page)
//   --lock-test <copy.ocam>         with --smoke-test: copy the project to <copy.ocam> and open
//                                   it: the window holds its lock file, a second lock of this
//                                   process leaves the file to it, and a new document gives it
//                                   back
//   --agent-attach-test <oxcam-cli> with --smoke-test of a project of the test's own: drive
//                                   `oxcam-cli mcp --attach` against the window
//                                   (AgentAttachCheck)
//   --stock-wait-test               with --smoke-test of a project whose first setup has a rest
//                                   operation after its first operation: change the first, and
//                                   again while it generates; the rest operation shows waiting
//                                   for the stock until the ones before it are generated, and
//                                   the toolpaths generate in setup order (exit 20 when not, #200)
//   --tapping-feed-test             with --select-operation (an M10 x 1.5 tap): the Feed row of
//                                   the Cutting tab is the posted G84's F with its pitch and
//                                   speed, also at a new spindle speed (exit 18 when not, #87)
//   --coolant-test                  with --select-operation: the Cutting tab's Coolant list is
//                                   the machine's options with its groups' names; a choice is
//                                   the operation's own (Reset to preset clears it), and a
//                                   coolant the machine lacks is shown with the refusal (exit 19
//                                   when not, DL-0116)
//   --check-box-text-test           with --select-operation of a drilling operation: the text
//                                   beside the Geometry tab's same-size box follows the box's
//                                   enabled state, ticks it when clicked, and is destroyed with
//                                   it when another operation is selected (exit 21 when not)
//   --toolpath-issues-test <kind>   with --select-operation: the page's box shows none, warning
//                                   or error
//   --color-scheme <scheme>         choose the theme (system, light, dark) as Preferences does
//   --expect-interface <look>       exit 0 when the interface shows light or dark, then exit
//   --project-view-test <png>       with --smoke-test: the tree's run times, the tool picker,
//                                   the tool library window (saved), F5 at operation 1's start
//   --sketch-test <png>             with --smoke-test: Setup > New Sketch; draw a rectangle, fix
//                                   a corner, dimension two sides, a circle in it; drag, undo,
//                                   redo, a conflicting dimension; save the window, finish, and
//                                   check the project's sketch and its undo step
//   --choose-tool-test <png>        with --smoke-test and --tool-library <lib>: choose a tool for
//                                   operation 1 from <lib> as its picker does: Select, blue, left
//                                   of Close; the window saved; Select gives the operation tool 1
//                                   and its first preset, then, with its second preset
//                                   highlighted, that preset (#181)
//   --tool-picks-holes-test <png>   with --smoke-test of the holes project and --tool-library
//                                   <lib> (tool 6 a drill): a tool chosen (Tool list, library)
//                                   for the drilling operation with holes stays on Cutting; for a
//                                   new one it shows Geometry, its holes being picked; the panel
//                                   saved while picking (#182)
//

#include "AgentAttachCheck.hpp"
#include "AppStartup.hpp"
#include "AppUpdateCheck.hpp"
#include "Appearance.hpp"
#include "ComboLists.hpp"
#include "CopyHoldersCheck.hpp"
#include "CuttingPresetDialog.hpp"
#include "DocumentProbe.hpp"
#include "EditToolCheck.hpp"
#include "FileOpenCheck.hpp"
#include "Focus.hpp"
#include "FormulaFieldsCheck.hpp"
#include "FormulaPlacesCheck.hpp"
#include "GeometryRowsCheck.hpp"
#include "HelpMenuCheck.hpp"
#include "HolderEditorCheck.hpp"
#include "HolderImportDialog.hpp"
#include "ImportReportDialog.hpp"
#include "InProcessStockCheck.hpp"
#include "InsertCheck.hpp"
#include "InspectionCheck.hpp"
#include "InspectionDefaultsCheck.hpp"
#include "InspectionPickCheck.hpp"
#include "JawOffsetCheck.hpp"
#include "JawSets.hpp"
#include "LatheBlockFieldsCheck.hpp"
#include "LatheFittingsDialog.hpp"
#include "LibrariesMenuCheck.hpp"
#include "LibraryHolderCheck.hpp"
#include "LoadLimitCheck.hpp"
#include "MachineLibrary.hpp"
#include "MachineLibraryDialog.hpp"
#include "MachinePartsImportDialog.hpp"
#include "MainWindow.hpp"
#include "MenuScreenshot.hpp"
#include "ModelEyeCheck.hpp"
#include "OcctView.hpp"
#include "OpenCamSettings.hpp"
#include "OperationDefaults.hpp"
#include "OperationDefaultsCheck.hpp"
#include "OrbitCheck.hpp"
#include "ParallelsCheck.hpp"
#include "PickExitCheck.hpp"
#include "PickWaitsCheck.hpp"
#include "PostCopyCheck.hpp"
#include "PostDefaultsCheck.hpp"
#include "PostDeleteCheck.hpp"
#include "PostDialog.hpp"
#include "PostEditCheck.hpp"
#include "PostProcessDialog.hpp"
#include "PostRenameCheck.hpp"
#include "PostsListCheck.hpp"
#include "PostsScreenshots.hpp"
#include "PreferencesDialog.hpp"
#include "ProjectTree.hpp"
#include "ProjectVariablesCheck.hpp"
#include "PropertyPanel.hpp"
#include "SetupPlacementPanel.hpp"
#include "SetupSheetCheck.hpp"
#include "SimulationPanel.hpp"
#include "SketchEditor.hpp"
#include "SoftJawsCheck.hpp"
#include "StartHub.hpp"
#include "ToolFoldersCheck.hpp"
#include "ToolLibraries.hpp"
#include "ToolLibrariesDialog.hpp"
#include "ToolLibraryDialog.hpp"
#include "ToolTips.hpp"
#include "ToolTypesCheck.hpp"
#include "ToolpathDataDialog.hpp"
#include "Translations.hpp"
#include "TreeRenameCheck.hpp"
#include "TreeStockCheck.hpp"
#include "TurningSpindleCheck.hpp"
#include "TurretPreview.hpp"
#include "TurretWindow.hpp"
#include "UnfinishedEditsCheck.hpp"
#include "UnitFieldsCheck.hpp"
#include "Units.hpp"
#include "ViewResizeCheck.hpp"
#include "WheelGuard.hpp"
#include "WorkholdingLibrary.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "WorkholdingSetupDialog.hpp"
#include "WorkholdingTreeCheck.hpp"
#include "WorkholdingUnitsCheck.hpp"
#include "WorkholdingWizard.hpp"
#include "WrappedPickCheck.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/Assembly.hpp>
#include <ocam/cad/Datum.hpp>
#include <ocam/cad/Features.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/LatheFitting.hpp>
#include <ocam/document/LatheMachine.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectLock.hpp>
#include <ocam/document/StepBodies.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Release.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/view/ProjectScene.hpp>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineParser>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressDialog>
#include <QProxyStyle>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyleOption>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextDocument>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QWheelEvent>
#include <V3d.hxx>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>

using namespace ocam::gui::test; // the probes
using ocam::gui::testJawSets;

namespace {

/// Right-clicks the current item of the project tree and chooses an item of the menu that opens,
/// as the user would. Blocks while the menu is open, as the menu does; false when it has no such
/// item.
/// Shows the tab `key` of the operation page in the Properties panel; false when it has none.
bool showOperationTab(ocam::gui::MainWindow& window, const QString& key) {
    auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("operationTabs"));
    QWidget* tab = tabs ? tabs->findChild<QWidget*>(QStringLiteral("tab_") + key) : nullptr;
    if (!tab) {
        return false;
    }
    tabs->setCurrentWidget(tab);
    QApplication::processEvents();
    return true;
}

/// --geometry-tab-test: the Geometry tab of a new 2D contour, not cramped (#142). Checks the
/// tab's spacing (PropertyPanelProbe::geometryTabProblems) at rest, while picking in Closed and
/// in Open (Finish shows only once an edge of an open contour is clicked: the edge at `first`),
/// and with a start point set, then reset with the row's reset. Saves the Properties panel, its
/// dock floated at 360x900, while the open contour is being picked to `png` and with the start
/// point set to `png` with "_start" before ".png". Prints what is wrong; empty when nothing is.
QStringList geometryTabCheck(ocam::gui::MainWindow& window, const ocam::Vec3& first,
                             const QString& png, bool quiet) {
    using ocam::gui::test::MainWindowProbe;
    using ocam::gui::test::OcctViewProbe;
    using ocam::gui::test::PropertyPanelProbe;
    QStringList problems;
    const auto wait = [](int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
    };
    MainWindowProbe probe(window);
    const auto& setup = probe.document()->project().setups.front();
    if (setup.operations.empty() || setup.operations.back().type != "contour2d") {
        return {QStringLiteral("no 2D contour was added")};
    }
    const ocam::Uuid id = setup.operations.back().id;
    PropertyPanelProbe panel(*probe.propertyPanel());
    const auto shown = [&]<typename T>(const QString& name, T*) -> T* {
        for (T* w : window.findChildren<T*>(name)) {
            if (w->isVisible()) {
                return w;
            }
        }
        return nullptr;
    };
    // The panel with the room of a tall dock on its own, as --screenshot-properties.
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("propertiesDock"));
    if (!dock) {
        return {QStringLiteral("no Properties dock")};
    }
    if (quiet) {
        dock->setAttribute(Qt::WA_ShowWithoutActivating);
    }
    dock->setFloating(true);
    if (quiet) {
        dock->move(-20000, -20000);
    }
    dock->resize(360, 900);
    wait(500);
    showOperationTab(window, QStringLiteral("geometry"));
    wait(200);
    const auto check = [&](const QString& when) {
        for (const QString& p : panel.geometryTabProblems()) {
            problems << when + QStringLiteral(": ") + p;
        }
    };
    const auto save = [&](const QString& path) {
        if (!path.isEmpty() && !probe.propertyPanel()->grab().save(path)) {
            problems << QStringLiteral("failed to save %1").arg(path);
        }
    };
    const auto finishShown = [&] {
        return shown(QStringLiteral("geometryFinishContour"), static_cast<QPushButton*>(nullptr));
    };
    check(QStringLiteral("at rest"));
    if (shown(QStringLiteral("geometryPickModes"), static_cast<QWidget*>(nullptr))) {
        problems << QStringLiteral("the Contour mode shows while not picking");
    }
    // Select (Done while picking): the first of the buttons under the list.
    const auto selectButton = [&]() -> QPushButton* {
        auto* row = shown(QStringLiteral("geometryButtons"), static_cast<QWidget*>(nullptr));
        QList<QPushButton*> buttons =
            row ? row->findChildren<QPushButton*>() : QList<QPushButton*>{};
        std::sort(buttons.begin(), buttons.end(),
                  [](const QPushButton* a, const QPushButton* b) { return a->x() < b->x(); });
        return buttons.isEmpty() ? nullptr : buttons.front();
    };
    QPushButton* select = selectButton();
    if (!select) {
        return problems << QStringLiteral("no Select under the geometry list");
    }
    select->click();
    wait(500);
    check(QStringLiteral("picking in Closed"));
    QToolButton* open =
        shown(QStringLiteral("geometryPickOpen"), static_cast<QToolButton*>(nullptr));
    if (!open) {
        return problems << QStringLiteral("no Closed and Open while picking");
    }
    if (finishShown()) {
        problems << QStringLiteral("Finish shows in Closed");
    }
    open->click();
    wait(300);
    if (finishShown()) {
        problems << QStringLiteral("Finish shows in Open before an edge is clicked");
    }
    ocam::gui::OcctView* view = probe.view();
    view->snapView(V3d_Zpos, false);
    wait(200);
    emit view->selectionChanged(
        OcctViewProbe(*view).pickAt(OcctViewProbe(*view).widgetPoint(first)));
    wait(500);
    if (!finishShown()) {
        problems << QStringLiteral("no Finish once an edge of an open contour is clicked");
    }
    check(QStringLiteral("building an open contour"));
    showOperationTab(window, QStringLiteral("geometry"));
    wait(200);
    save(png);
    if (QPushButton* finish = finishShown()) {
        finish->click();
        wait(300);
    }
    if (QPushButton* done = panel.geometryPicking() ? selectButton() : nullptr) {
        done->click();
        wait(300);
    }
    // A start point: the value once and a reset, which goes back to automatic.
    const auto& models = probe.document()->project().models;
    if (models.empty()) {
        return problems << QStringLiteral("the project has no model");
    }
    ocam::document::ShapeRef vertex;
    vertex.modelId = models.front().id;
    vertex.type = ocam::cad::SubShapeType::Vertex;
    vertex.index = 1;
    panel.setStartPoint(id, vertex);
    wait(500);
    showOperationTab(window, QStringLiteral("geometry"));
    wait(200);
    check(QStringLiteral("with a start point"));
    QString startPng = png;
    startPng.replace(QStringLiteral(".png"), QStringLiteral("_start.png"));
    save(png.isEmpty() ? QString() : startPng);
    auto* reset = shown(QStringLiteral("startPointReset"), static_cast<QToolButton*>(nullptr));
    if (!reset) {
        return problems << QStringLiteral("no reset with a start point set");
    }
    reset->click();
    wait(500);
    const auto* op = probe.document()->project().findOperation(id);
    if (!op || op->startPoint) {
        problems << QStringLiteral("the reset did not make the start point automatic");
    }
    check(QStringLiteral("after the reset"));
    return problems;
}

/// --open-contour-test: the pick bar on a new 2D contour (#112, #117). Its Contour mode offers
/// Closed and Open (a face is clicked in Closed). Open: clicks the edge at `first`, then one that
/// no edges join it to (`apart`, refused), then one that does (`next`), and finishes: one open
/// contour of two edges, numbered together, listed as its name and a settings button that opens its
/// Reverse side and Extend start and end (saved to `dialogPng` when given), and drawn in the view
/// with its side and direction. Choosing the other side moves the drawing, and Extend start (opened
/// by a double-click on the row) lengthens it. A double-click on `apart` makes it an open contour
/// of its own; in Contour mode a Shift-click on it takes it out, and another adds it again on its
/// own. Prints what is wrong; empty when nothing is.
QStringList openContourCheck(ocam::gui::MainWindow& window, const ocam::Vec3& first,
                             const ocam::Vec3& apart, const ocam::Vec3& next,
                             const QString& dialogPng) {
    using ocam::gui::test::MainWindowProbe;
    using ocam::gui::test::OcctViewProbe;
    using ocam::gui::test::PropertyPanelProbe;
    QStringList problems;
    const auto wait = [](int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
    };
    MainWindowProbe probe(window);
    const auto& setup = probe.document()->project().setups.front();
    if (setup.operations.empty() || setup.operations.back().type != "contour2d") {
        return {QStringLiteral("no 2D contour was added")};
    }
    const ocam::Uuid id = setup.operations.back().id;
    const auto geometry = [&] {
        const auto* op = probe.document()->project().findOperation(id);
        return op ? op->geometry : std::vector<ocam::document::ShapeRef>{};
    };
    // A widget of the page shown now (not one of a page being replaced).
    const auto shown = [&]<typename T>(const QString& name, T*) -> T* {
        for (T* w : window.findChildren<T*>(name)) {
            if (w->isVisible()) {
                return w;
            }
        }
        return nullptr;
    };
    // The same once it is there, up to 5 s. A change rebuilds the page on a later turn of the
    // event loop, and a new page's rows are shown on the turn after that (QLayout shows a widget
    // added to a visible page with a queued call): on a loaded machine (CI) one rebuild can take
    // longer than a fixed wait, which then ends with the page there and its rows not yet shown.
    const auto waitShown = [&]<typename T>(const QString& name, T* none) -> T* {
        QElapsedTimer clock;
        clock.start();
        T* w = nullptr;
        while (!(w = shown(name, none)) && clock.elapsed() < 5000) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
        return w;
    };
    ocam::gui::OcctView* view = probe.view();
    view->snapView(V3d_Zpos, false);
    wait(200);
    const auto click = [&](const ocam::Vec3& p, bool shift = false, bool second = false) {
        const QString picked = OcctViewProbe(*view).pickAt(OcctViewProbe(*view).widgetPoint(p));
        std::printf("clicked (%g, %g, %g)%s%s: %s\n", p.x(), p.y(), p.z(),
                    shift ? " with Shift" : "", second ? " (double-click)" : "",
                    qPrintable(picked));
        OcctViewProbe(*view).setLastClick(shift, second);
        emit view->selectionChanged(picked); // as a click in the view does
        OcctViewProbe(*view).setLastClick(false, false);
        wait(300);
    };
    const QString selectText = QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
    for (QPushButton* b : window.findChildren<QPushButton*>()) {
        if (b->text() == selectText && b->isVisible()) {
            b->click();
            break;
        }
    }
    wait(500);
    QToolButton* open =
        waitShown(QStringLiteral("geometryPickOpen"), static_cast<QToolButton*>(nullptr));
    if (!open ||
        !shown(QStringLiteral("geometryPickContour"), static_cast<QToolButton*>(nullptr))) {
        return {QStringLiteral("no Contour mode bar with Closed and Open while picking")};
    }
    if (shown(QStringLiteral("geometryPickEdge"), static_cast<QToolButton*>(nullptr)) ||
        shown(QStringLiteral("geometryPickClosed"), static_cast<QToolButton*>(nullptr)) ||
        shown(QStringLiteral("geometryPickFace"), static_cast<QToolButton*>(nullptr))) {
        problems << QStringLiteral("the bar still has Single edge, Closed contour or Face");
    }
    open->click();
    wait(300);
    click(first);
    click(apart);
    const std::size_t marked = OcctViewProbe(*view).markedShapes();
    std::printf("picking: %zu in the list, %zu drawn\n", geometry().size(), marked);
    if (!geometry().empty()) {
        problems << QStringLiteral("the open contour was added before it was finished");
    }
    if (marked != 1) {
        problems << QStringLiteral("%1 edges drawn while picking, not 1 (the edge no edges join "
                                   "was taken)")
                        .arg(marked);
    }
    click(next);
    QPushButton* finish =
        waitShown(QStringLiteral("geometryFinishContour"), static_cast<QPushButton*>(nullptr));
    if (!finish || !finish->isEnabled()) {
        return problems << QStringLiteral("no Finish to press");
    }
    finish->click();
    wait(500);
    auto list = geometry();
    std::printf("finished: %zu edge(s), contours", list.size());
    for (const auto& r : list) {
        std::printf(" %d", r.contour);
    }
    std::printf("\n");
    if (list.size() != 2 || list[0].contour == 0 || list[0].contour != list[1].contour) {
        problems << QStringLiteral("finishing did not make one contour of two edges");
    }
    // The row is the name and a settings button; the settings open in a dialog.
    const auto settingsButton = [&]() -> QToolButton* {
        auto* rows =
            waitShown(QStringLiteral("operationGeometryList"), static_cast<QListWidget*>(nullptr));
        if (!rows || rows->count() != 1) {
            return nullptr;
        }
        QWidget* row = rows->itemWidget(rows->item(0));
        return row ? row->findChild<QToolButton*>(QStringLiteral("geometryContourSettings"))
                   : nullptr;
    };
    const auto settingsDialog = []() -> QDialog* {
        for (QWidget* w : QApplication::topLevelWidgets()) {
            if (w->objectName() == QStringLiteral("contourSettings") && w->isVisible()) {
                return qobject_cast<QDialog*>(w);
            }
        }
        return nullptr;
    };
    auto* rows =
        waitShown(QStringLiteral("operationGeometryList"), static_cast<QListWidget*>(nullptr));
    if (!rows || rows->count() != 1) {
        problems << QStringLiteral("the list does not show one row");
    } else if (QWidget* row = rows->itemWidget(rows->item(0))) {
        const auto* label = row->findChild<QLabel*>();
        if (!label || !label->text().startsWith(
                          QCoreApplication::translate("ocam::gui::PropertyPanel", "Open contour %1")
                              .arg(1)
                              .left(12))) {
            problems << QStringLiteral("the row is not an open contour: %1")
                            .arg(label ? label->text() : QString());
        }
        if (row->findChild<QComboBox*>() || row->findChild<QAbstractSpinBox*>() ||
            row->findChild<QCheckBox*>()) {
            problems << QStringLiteral("the row still holds the settings themselves");
        }
    }
    QToolButton* settings = settingsButton();
    if (!settings) {
        return problems << QStringLiteral("the open contour's row has no settings button");
    }
    if (rows) {
        // The whole button inside the list (rows follow its width).
        const int right = settings->mapTo(rows->viewport(), QPoint(settings->width(), 0)).x();
        std::printf("settings button: right edge %d of %d\n", right, rows->viewport()->width());
        if (right > rows->viewport()->width()) {
            problems << QStringLiteral("the settings button runs past the list (%1 > %2)")
                            .arg(right)
                            .arg(rows->viewport()->width());
        }
    }
    settings->click();
    wait(300);
    QDialog* dialog = settingsDialog();
    if (!dialog) {
        return problems << QStringLiteral("the settings button opened no dialog");
    }
    auto* side = dialog->findChild<QCheckBox*>(QStringLiteral("geometryReverseSide"));
    if (!side || side->isChecked() || dialog->findChild<QComboBox*>() ||
        !dialog->findChild<ocam::gui::LengthSpinBox*>(QStringLiteral("geometryExtendStart")) ||
        !dialog->findChild<ocam::gui::LengthSpinBox*>(QStringLiteral("geometryExtendEnd"))) {
        problems << QStringLiteral("the open contour's settings have no Reverse side (clear), "
                                   "or no Extend start and end");
    }
    if (dialog->findChild<QCheckBox*>(QStringLiteral("geometryReverse"))) {
        problems << QStringLiteral("a new open contour's settings show Other end");
    }
    if (!dialogPng.isEmpty()) {
        dialog->grab().save(dialogPng);
    }
    // The view draws its side and direction; the other side moves the drawing.
    const auto runs = [&] {
        return OcctViewProbe(*view).contourRunMarks();
    };
    const auto before = runs();
    std::printf("runs drawn: %zu\n", OcctViewProbe(*view).contourRuns());
    if (before.size() != 1 || before.front().path.size() < 2) {
        problems << QStringLiteral("the view does not draw the open contour's run");
    }
    if (side) {
        side->setChecked(true);
        dialog->accept();
        wait(500);
        const auto after = runs();
        list = geometry();
        std::printf("other side: side %d, runs %zu\n", list.empty() ? -1 : int(list[0].side),
                    after.size());
        if (list.size() != 2 || list[0].side == ocam::document::GeometrySide::Default ||
            list[0].side != list[1].side) {
            problems << QStringLiteral("choosing the other side did not store it on the contour");
        }
        if (after.size() != 1 || before.empty() || after.front().path == before.front().path) {
            problems << QStringLiteral("choosing the other side did not move the drawing");
        }
    } else {
        dialog->reject();
        wait(300);
    }
    // A double-click on the row opens the settings too; Extend start lengthens the drawing.
    if (rows =
            waitShown(QStringLiteral("operationGeometryList"), static_cast<QListWidget*>(nullptr));
        rows && rows->count() == 1) {
        emit rows->itemDoubleClicked(rows->item(0));
        wait(300);
    }
    dialog = settingsDialog();
    auto* extendStart =
        dialog ? dialog->findChild<ocam::gui::LengthSpinBox*>(QStringLiteral("geometryExtendStart"))
               : nullptr;
    if (!extendStart) {
        problems << QStringLiteral("a double-click on the row did not open its settings");
    } else {
        const auto unextended = runs();
        extendStart->setMm(5.0);
        dialog->accept();
        wait(500);
        list = geometry();
        const auto extended = runs();
        const auto length = [](const std::vector<ocam::Vec3>& path) {
            double l = 0.0;
            for (std::size_t k = 0; k + 1 < path.size(); ++k) {
                l += (path[k + 1] - path[k]).norm();
            }
            return l;
        };
        const double grew = extended.empty() || unextended.empty()
                                ? 0.0
                                : length(extended.front().path) - length(unextended.front().path);
        std::printf("extend start 5 mm: stored %g, drawn %.3f mm longer\n",
                    list.empty() ? -1.0 : list[0].extendStart, grew);
        if (list.size() != 2 || std::abs(list[0].extendStart - 5.0) > 1e-9 ||
            std::abs(list[1].extendStart - 5.0) > 1e-9) {
            problems << QStringLiteral("Extend start was not stored on the contour");
        }
        if (list.size() == 2 && list[0].side == ocam::document::GeometrySide::Default) {
            problems << QStringLiteral("OK on Extend start lost the side chosen before");
        }
        if (std::abs(grew - 5.0) > 0.05) {
            problems << QStringLiteral("the drawing did not run 5 mm further (%1)").arg(grew);
        }
    }
    // The bar gone: says whether picking stopped or the bar is there but not shown (it went
    // once on CI, under load, and not since).
    const auto barGone = [&](const QString& button) {
        const bool picking = PropertyPanelProbe(*probe.propertyPanel()).geometryPicking() == id;
        const auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("operationTabs"));
        const QWidget* tab = tabs ? tabs->currentWidget() : nullptr;
        return QStringLiteral("the pick bar went away (picking %1, %2 %3 button(s), none shown, "
                              "tab %4, %5 edge(s))")
            .arg(picking ? QStringLiteral("on") : QStringLiteral("off"))
            .arg(window.findChildren<QToolButton*>(button).size())
            .arg(button)
            .arg(tab ? tab->objectName() : QStringLiteral("none"))
            .arg(geometry().size());
    };
    // A button of the bar once the page shown has it.
    const auto barButton = [&](const QString& name) {
        return waitShown(name, static_cast<QToolButton*>(nullptr));
    };
    // One edge, finished by a double-click: an open contour of its own.
    if (!(open = barButton(QStringLiteral("geometryPickOpen")))) {
        return problems << barGone(QStringLiteral("geometryPickOpen"));
    }
    open->click();
    wait(300);
    click(apart);
    click(apart, false, true);
    list = geometry();
    std::printf("double-click: %zu edge(s)\n", list.size());
    if (list.size() != 3 || list[2].contour == 0 || list[2].contour == list[0].contour) {
        problems << QStringLiteral("a double-click did not add the edge as a contour of its own");
    }
    // Contour mode: a Shift-click takes one edge, as an open contour of its own.
    QToolButton* contour = barButton(QStringLiteral("geometryPickContour"));
    if (!contour) {
        return problems << barGone(QStringLiteral("geometryPickContour"));
    }
    contour->click();
    wait(300);
    click(apart, true);
    const std::size_t without = geometry().size();
    click(apart, true);
    list = geometry();
    std::printf("Shift-click: %zu then %zu edge(s)\n", without, list.size());
    if (without != 2 || list.size() != 3 || list[2].contour == 0 ||
        list[2].contour == list[0].contour) {
        problems << QStringLiteral("Shift-clicks did not take the edge out and add it again as a "
                                   "contour of its own");
    }
    if (PropertyPanelProbe(*probe.propertyPanel()).geometryPicking() != id) {
        problems << QStringLiteral("picking stopped");
    }
    return problems;
}

/// --open-contour-path-test: filling the gap of an open contour (#212). On a new 2D contour, in
/// the pick bar's Open mode: clicks the edge at `first`, then the one at `apart` (no edge of
/// the chain touches it): the chain holds three edges, the one between them added. Then clicks
/// the edges at `sideA` and `sideB` (the two that could join them; one is in the chain now, the
/// other would close it): the chain keeps its three edges, and the one that would close it is
/// refused with a prompt saying so. Finish adds them as one open contour. Prints what is wrong;
/// empty when nothing is.
QStringList openContourPathCheck(ocam::gui::MainWindow& window, const ocam::Vec3& first,
                                 const ocam::Vec3& apart, const ocam::Vec3& sideA,
                                 const ocam::Vec3& sideB) {
    using ocam::gui::test::MainWindowProbe;
    using ocam::gui::test::OcctViewProbe;
    QStringList problems;
    const auto wait = [](int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
    };
    MainWindowProbe probe(window);
    const auto& setup = probe.document()->project().setups.front();
    if (setup.operations.empty() || setup.operations.back().type != "contour2d") {
        return {QStringLiteral("no 2D contour was added")};
    }
    const ocam::Uuid id = setup.operations.back().id;
    const auto geometry = [&] {
        const auto* op = probe.document()->project().findOperation(id);
        return op ? op->geometry : std::vector<ocam::document::ShapeRef>{};
    };
    // A widget of the page shown now once it is there, up to 5 s (see openContourCheck).
    const auto waitShown = [&]<typename T>(const QString& name, T*) -> T* {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 5000) {
            for (T* w : window.findChildren<T*>(name)) {
                if (w->isVisible()) {
                    return w;
                }
            }
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
        return nullptr;
    };
    ocam::gui::OcctView* view = probe.view();
    view->snapView(V3d_Zpos, false);
    wait(200);
    // A click in the view, and what the status bar says then.
    const auto click = [&](const ocam::Vec3& p) {
        const QString picked = OcctViewProbe(*view).pickAt(OcctViewProbe(*view).widgetPoint(p));
        window.statusBar()->clearMessage();
        emit view->selectionChanged(picked); // as a click in the view does
        wait(300);
        const QString said = window.statusBar()->currentMessage();
        std::printf("clicked (%g, %g, %g): %s; %zu drawn; \"%s\"\n", p.x(), p.y(), p.z(),
                    qPrintable(picked), OcctViewProbe(*view).markedShapes(), qPrintable(said));
        return said;
    };
    const QString selectText = QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
    for (QPushButton* b : window.findChildren<QPushButton*>()) {
        if (b->text() == selectText && b->isVisible()) {
            b->click();
            break;
        }
    }
    wait(500);
    QToolButton* open =
        waitShown(QStringLiteral("geometryPickOpen"), static_cast<QToolButton*>(nullptr));
    if (!open) {
        return {QStringLiteral("no Open contour mode while picking")};
    }
    open->click();
    wait(300);
    click(first);
    if (OcctViewProbe(*view).markedShapes() != 1) {
        return {QStringLiteral("the first edge did not start the open contour")};
    }
    click(apart);
    if (const std::size_t marked = OcctViewProbe(*view).markedShapes(); marked != 3) {
        problems << QStringLiteral("%1 edges in the open contour after the edge apart, not 3 (it, "
                                   "the first and the one between)")
                        .arg(marked);
    }
    // The edge of the part at a project point, for the hover.
    const auto edgeAt = [&](const ocam::Vec3& p) {
        const auto& project = probe.document()->project();
        const ocam::Uuid modelId = project.setups.front().modelId.value_or(ocam::Uuid());
        const ocam::document::ModelEntry* entry = project.findModel(modelId);
        const ocam::cad::Model* model = probe.document()->model(modelId);
        int found = 0;
        double nearest = 1e-3;
        for (int i = 1;
             entry && model && i <= ocam::cad::subShapeCount(*model, ocam::cad::SubShapeType::Edge);
             ++i) {
            const ocam::Vec3 c =
                entry->placement.toParent() *
                ocam::cad::signatureOf(*model, ocam::cad::SubShapeType::Edge, i).centroid;
            if ((c - p).norm() < nearest) {
                nearest = (c - p).norm();
                found = i;
            }
        }
        return std::pair{modelId, found};
    };
    ocam::gui::PropertyPanel* panel = probe.propertyPanel();
    bool refusedClosing = false;
    for (const ocam::Vec3& side : {sideA, sideB}) {
        // Hovered (the refusal shows for the edge that would close), clicked, then left for
        // empty space: what the click said stays (#212).
        const auto [modelId, index] = edgeAt(side);
        if (index == 0) {
            problems << QStringLiteral("no edge of the part at (%1, %2, %3)")
                            .arg(side.x())
                            .arg(side.y())
                            .arg(side.z());
            continue;
        }
        panel->hoverOutline(modelId, index);
        const QString hovered = window.statusBar()->currentMessage();
        const QString said = click(side);
        panel->hoverOutline(ocam::Uuid(), 0);
        const QString left = window.statusBar()->currentMessage();
        std::printf("hovered: \"%s\"; left: \"%s\"\n", qPrintable(hovered), qPrintable(left));
        if (left != said) {
            problems << QStringLiteral("leaving the edge replaced what the click said (\"%1\") "
                                       "with \"%2\"")
                            .arg(said, left);
        }
        refusedClosing = refusedClosing || said.contains(QStringLiteral("would close"));
        if (said.contains(QStringLiteral("would close")) &&
            !hovered.contains(QStringLiteral("would close"))) {
            problems << QStringLiteral("hovering the edge that would close the contour did not "
                                       "say so");
        }
        if (const std::size_t marked = OcctViewProbe(*view).markedShapes(); marked != 3) {
            problems << QStringLiteral("a click on a side changed the open contour to %1 edges")
                            .arg(marked);
        }
    }
    if (!refusedClosing) {
        problems << QStringLiteral("no prompt that the edge would close the open contour");
    }
    if (!geometry().empty()) {
        problems << QStringLiteral("the open contour was added before it was finished");
    }
    QPushButton* finish =
        waitShown(QStringLiteral("geometryFinishContour"), static_cast<QPushButton*>(nullptr));
    if (!finish || !finish->isEnabled()) {
        return problems << QStringLiteral("no Finish to press");
    }
    finish->click();
    wait(500);
    const auto list = geometry();
    std::printf("finished: %zu edge(s), contours", list.size());
    for (const auto& r : list) {
        std::printf(" %d", r.contour);
    }
    std::printf("\n");
    if (list.size() != 3 ||
        std::any_of(list.begin(), list.end(), [&](const ocam::document::ShapeRef& r) {
            return r.contour == 0 || r.contour != list.front().contour;
        })) {
        problems << QStringLiteral("finishing did not make one contour of three edges");
    }
    // The project now (the commits replaced the one `setup` was in).
    const auto chain = ocam::document::contourChain(
        *probe.document(), probe.document()->project().setups.front(), list, 1e-3);
    if (!chain || chain->path.isClosed()) {
        problems << QStringLiteral("the contour added is not one open chain");
    }
    return problems;
}

/// --contour-settings-place-test: where a contour's settings open (#149). The open contour of
/// the edge at `edge` (Open contour, a click and a double-click on it): its settings open against
/// the 3D view's left edge, inside it, and not modal; moved by the user, the next open where they
/// were left, while that is on a screen, and at the view's left edge again when it is not; and
/// they close when another item is selected.
QStringList contourSettingsPlaceCheck(ocam::gui::MainWindow& window, const ocam::Vec3& edge) {
    using ocam::gui::test::MainWindowProbe;
    using ocam::gui::test::OcctViewProbe;
    using ocam::gui::test::PropertyPanelProbe;
    QStringList problems;
    const auto wait = [](int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
    };
    // Waits for `done`, up to `ms` (a loaded machine runs tests side by side): whether it came.
    const auto waitUntil = [](const std::function<bool()>& done, int ms) {
        QElapsedTimer clock;
        clock.start();
        while (!done()) {
            if (clock.elapsed() > ms) {
                return false;
            }
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
        return true;
    };
    MainWindowProbe probe(window);
    const auto& setup = probe.document()->project().setups.front();
    if (setup.operations.empty() || setup.operations.back().type != "contour2d") {
        return {QStringLiteral("no 2D contour was added")};
    }
    const ocam::Uuid id = setup.operations.back().id;
    const auto geometryCount = [&] {
        const auto* op = probe.document()->project().findOperation(id);
        return op ? op->geometry.size() : std::size_t(0);
    };
    const auto shown = [&]<typename T>(const QString& name, T*) -> T* {
        for (T* w : window.findChildren<T*>(name)) {
            if (w->isVisible()) {
                return w;
            }
        }
        return nullptr;
    };
    ocam::gui::OcctView* view = probe.view();
    view->snapView(V3d_Zpos, false);
    wait(500);
    const auto click = [&](const ocam::Vec3& p, bool second) {
        const QString picked = OcctViewProbe(*view).pickAt(OcctViewProbe(*view).widgetPoint(p));
        std::printf("clicked (%g, %g, %g)%s: %s\n", p.x(), p.y(), p.z(),
                    second ? " (double-click)" : "", qPrintable(picked));
        OcctViewProbe(*view).setLastClick(false, second);
        emit view->selectionChanged(picked); // as a click in the view does
        OcctViewProbe(*view).setLastClick(false, false);
        wait(300);
    };
    const QString selectText = QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
    for (QPushButton* b : window.findChildren<QPushButton*>()) {
        if (b->text() == selectText && b->isVisible()) {
            b->click();
            break;
        }
    }
    QToolButton* open = nullptr;
    if (!waitUntil(
            [&] {
                return (open = shown(QStringLiteral("geometryPickOpen"),
                                     static_cast<QToolButton*>(nullptr))) != nullptr;
            },
            5000)) {
        return {QStringLiteral("no Open contour on the pick bar")};
    }
    open->click();
    wait(300);
    click(edge, false);
    click(edge, true); // the double-click finishes it: an open contour of one edge
    if (!waitUntil([&] { return geometryCount() == 1; }, 5000)) {
        return {QStringLiteral("the edge did not become an open contour (%1 items)")
                    .arg(geometryCount())};
    }
    PropertyPanelProbe panel(*probe.propertyPanel());
    // The settings button of the list's one row, on the page shown now (the page is rebuilt
    // after an edit, later on a loaded machine).
    const auto settingsButton = [&]() -> QToolButton* {
        auto* rows =
            shown(QStringLiteral("operationGeometryList"), static_cast<QListWidget*>(nullptr));
        QWidget* row = rows && rows->count() == 1 ? rows->itemWidget(rows->item(0)) : nullptr;
        return row ? row->findChild<QToolButton*>(QStringLiteral("geometryContourSettings"))
                   : nullptr;
    };
    const auto openSettings = [&]() -> QDialog* {
        QToolButton* settings = nullptr;
        if (!waitUntil([&] { return (settings = settingsButton()) != nullptr; }, 5000)) {
            auto* rows =
                shown(QStringLiteral("operationGeometryList"), static_cast<QListWidget*>(nullptr));
            std::printf("no settings button: list %s, %d row(s)\n", rows ? "shown" : "not shown",
                        rows ? rows->count() : -1);
            return nullptr;
        }
        settings->click();
        QDialog* dialog = nullptr;
        waitUntil(
            [&] {
                dialog = panel.contourSettings();
                return dialog && dialog->isVisible();
            },
            5000);
        if (dialog && dialog->isVisible()) {
            wait(200); // the position it was shown at is taken once it is placed
            return dialog;
        }
        std::printf("the settings button opened %s\n", dialog ? "a hidden dialog" : "no dialog");
        return nullptr;
    };
    const QRect viewRect(view->mapToGlobal(QPoint(0, 0)), view->size());
    // At the view's left edge: the corner inside the view, a small margin from its left side.
    const auto atLeftEdge = [&](QDialog* dialog, const char* when) {
        const QPoint corner = dialog->frameGeometry().topLeft();
        std::printf("%s: settings at (%d, %d), view (%d, %d) %dx%d\n", when, corner.x(), corner.y(),
                    viewRect.x(), viewRect.y(), viewRect.width(), viewRect.height());
        if (!viewRect.contains(corner) || corner.x() - viewRect.left() > 40 ||
            corner.y() - viewRect.top() > 60) {
            problems << QStringLiteral("%1: the settings are not at the view's left edge, inside "
                                       "it ((%2, %3) for the view at (%4, %5))")
                            .arg(QString::fromLatin1(when))
                            .arg(corner.x())
                            .arg(corner.y())
                            .arg(viewRect.x())
                            .arg(viewRect.y());
        }
    };
    QDialog* dialog = openSettings();
    if (!dialog) {
        return problems << QStringLiteral("the open contour's settings did not open");
    }
    atLeftEdge(dialog, "first");
    if (dialog->isModal() || QApplication::activeModalWidget()) {
        problems << QStringLiteral("the settings are modal: the view cannot be turned");
    }
    // Moved by the user to a place on a screen: the next settings open there.
    QScreen* screen = QGuiApplication::primaryScreen();
    const QPoint spot = screen->availableGeometry().topLeft() + QPoint(150, 120);
    dialog->move(spot);
    wait(300);
    const QPoint movedTo = dialog->pos();
    dialog->reject();
    wait(300);
    if (!panel.contourSettingsPos() || *panel.contourSettingsPos() != movedTo) {
        problems << QStringLiteral("the place the settings were moved to was not kept");
    }
    if ((dialog = openSettings())) {
        std::printf("moved: (%d, %d), reopened at (%d, %d)\n", movedTo.x(), movedTo.y(),
                    dialog->pos().x(), dialog->pos().y());
        if ((dialog->pos() - movedTo).manhattanLength() > 2) {
            problems << QStringLiteral("the settings did not open where they were moved to");
        }
        // Moved off every screen: the next open at the view's left edge again.
        dialog->move(-30000, -30000);
        wait(300);
        dialog->reject();
        wait(300);
    } else {
        problems << QStringLiteral("the settings did not open a second time");
    }
    if ((dialog = openSettings())) {
        atLeftEdge(dialog, "off the screens");
    } else {
        problems << QStringLiteral("the settings did not open a third time");
    }
    // Another item selected: the settings of the contour close.
    probe.selectFirstSetup();
    wait(400);
    if (panel.contourSettings()) {
        problems << QStringLiteral("the settings stayed open when the setup was selected");
    }
    return problems;
}

/// --select-adds-test: Select deselects what is selected in the view and adds nothing (#437);
/// each click while picking adds an edge or takes one out and leaves nothing selected, and the view
/// draws the operation's edges in their own colour (#112). The page shows a new 2D trace. Prints
/// what is wrong; empty when nothing is.
QStringList selectAddsCheck(ocam::gui::MainWindow& window, const ocam::Vec3& first,
                            const ocam::Vec3& second) {
    using ocam::gui::test::MainWindowProbe;
    using ocam::gui::test::OcctViewProbe;
    using ocam::gui::test::PropertyPanelProbe;
    QStringList problems;
    const auto wait = [](int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
    };
    MainWindowProbe probe(window);
    const auto& setup = probe.document()->project().setups.front();
    if (setup.operations.empty() || setup.operations.back().type != "trace2d") {
        return {QStringLiteral("no trace was added")};
    }
    const ocam::Uuid id = setup.operations.back().id;
    const auto geometry = [&] {
        const auto* op = probe.document()->project().findOperation(id);
        return op ? op->geometry : std::vector<ocam::document::ShapeRef>{};
    };
    ocam::gui::OcctView* view = probe.view();
    view->snapView(V3d_Zpos, false);
    wait(200);
    const auto click = [&](const QPoint& at) {
        const QString picked = OcctViewProbe(*view).pickAt(at);
        std::printf("clicked (%d, %d): %s\n", at.x(), at.y(), qPrintable(picked));
        emit view->selectionChanged(picked); // as a click in the view does
        wait(300);
        return picked;
    };
    const auto at = [&](const ocam::Vec3& p) {
        return OcctViewProbe(*view).widgetPoint(p);
    };
    const auto expect = [&](const char* when, std::size_t edges) {
        const auto list = geometry();
        const std::size_t selected = view->selectedShapes().size();
        const std::size_t marked = OcctViewProbe(*view).markedShapes();
        QStringList indices;
        for (const auto& r : list) {
            indices << QString::number(r.index);
        }
        std::printf("%s: %zu edge(s) [%s], %zu selected in the view, %zu drawn as geometry\n", when,
                    list.size(), qPrintable(indices.join(QLatin1Char(' '))), selected, marked);
        if (list.size() != edges) {
            problems
                << QStringLiteral("%1: %2 edges, not %3").arg(when).arg(list.size()).arg(edges);
        }
        if (selected != 0) {
            problems << QStringLiteral("%1: %2 still selected in the view").arg(when).arg(selected);
        }
        if (marked != list.size()) {
            problems << QStringLiteral("%1: the view draws %2 as geometry, the list has %3")
                            .arg(when)
                            .arg(marked)
                            .arg(list.size());
        }
        for (std::size_t i = 0; i < list.size(); ++i) {
            for (std::size_t j = i + 1; j < list.size(); ++j) {
                if (list[i].sameShape(list[j])) {
                    problems << QStringLiteral("%1: edge %2 is in the list twice")
                                    .arg(when)
                                    .arg(list[i].index);
                }
            }
        }
    };
    // Selected in the view before Select: Select clears it and waits (#437).
    if (click(at(first)).isEmpty() || view->selectedShapes().size() != 1) {
        return {QStringLiteral("clicking the first point selected nothing")};
    }
    const QString selectText = QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
    for (QPushButton* b : window.findChildren<QPushButton*>()) {
        if (b->text() == selectText && b->isVisible()) {
            b->click();
            break;
        }
    }
    wait(500);
    if (PropertyPanelProbe(*probe.propertyPanel()).geometryPicking() != id) {
        problems << QStringLiteral("Select did not start picking the trace's edges");
    }
    expect("after Select", 0);
    click(at(first));
    expect("clicked the first edge", 1);
    const ocam::document::ShapeRef firstEdge =
        geometry().empty() ? ocam::document::ShapeRef{} : geometry().front();
    click(at(second));
    expect("clicked the second edge", 2);
    click(QPoint(view->width() - 4, 4));
    expect("clicked empty space", 2);
    click(at(second));
    expect("clicked the second edge again", 1);
    if (!geometry().empty() && !geometry().front().sameShape(firstEdge)) {
        problems << QStringLiteral("the second click took out the first edge");
    }
    click(at(first));
    expect("clicked the first edge again", 0);
    return problems;
}

bool chooseFromTreeMenu(ocam::gui::MainWindow& window, const QString& item) {
    auto* tree = window.findChild<ocam::gui::ProjectTree*>();
    QTreeWidgetItem* current = tree ? tree->currentItem() : nullptr;
    if (!current) {
        return false;
    }
    auto chosen = std::make_shared<bool>(false);
    QTimer::singleShot(0, &window, [chosen, item] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) {
            return;
        }
        for (QAction* action : menu->actions()) {
            if (action->objectName() == item) {
                *chosen = true;
                menu->setActiveAction(action);
                QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(menu, &enter);
                return;
            }
        }
        menu->close();
    });
    const QPoint at = tree->visualItemRect(current).center();
    QContextMenuEvent click(QContextMenuEvent::Mouse, at, tree->viewport()->mapToGlobal(at));
    QApplication::sendEvent(tree->viewport(), &click);
    return *chosen;
}

/// The first entry under a list's "In your library" heading, or -1 when it has none.
int libraryEntry(const QComboBox* box) {
    bool under = false;
    for (int i = 0; i < box->count(); ++i) {
        if (ocam::gui::isListHeading(box, i)) {
            under = box->itemText(i) == QStringLiteral("In your library");
        } else if (box->itemText(i).isEmpty()) {
            if (under) {
                return -1; // a separator ends the group
            }
        } else if (under) {
            return i;
        }
    }
    return -1;
}

/// Whether an entry of the list has a tooltip holding `text`.
bool anyToolTipHolds(const QComboBox* box, const QString& text) {
    for (int i = 0; i < box->count(); ++i) {
        if (box->itemData(i, Qt::ToolTipRole).toString().contains(text)) {
            return true;
        }
    }
    return false;
}

/// Opens the list's pop-up and clicks the entry holding `text`, as a user would; false when the
/// list has no such entry or no click chose it. The list may be gone when it returns: a choice
/// that changes the project rebuilds the page it is on.
///
/// Under load (CI runs hundreds of tests at once on one display) a pop-up can open late, lay out
/// late, or be closed again before the click, so the click waits for the pop-up and its entry to
/// be shown, and the pop-up is opened and clicked again, a few times, when a click chose nothing.
/// The click is sent at once: its press tells the pop-up it is not the click that opened it
/// (QComboBox ignores a release that soon after opening only when no press came first), and any
/// wait is a chance for the pop-up to be closed.
bool chooseInPopup(QComboBox* box, const QString& text) {
    const auto settle = [] {
        for (int i = 0; i < 5; ++i) {
            QApplication::processEvents();
        }
    };
    // Lets the application work until `ready` holds, for up to `ms` milliseconds.
    const auto waitUntil = [](const auto& ready, int ms) {
        QElapsedTimer clock;
        clock.start();
        while (!ready()) {
            if (clock.elapsed() > ms) {
                return false;
            }
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
        return true;
    };
    const int i = box ? box->findText(text, Qt::MatchContains) : -1;
    if (i < 0) {
        return false;
    }
    const QPointer<QComboBox> still(box);
    // The list says a click chose an entry, whatever the window then makes of the choice (it may
    // put the list back, as for a tool an operation uses).
    auto chosen = std::make_shared<bool>(false);
    const QMetaObject::Connection heard =
        QObject::connect(box, &QComboBox::activated, box, [chosen] { *chosen = true; });
    constexpr int kTries = 5;
    for (int attempt = 0; attempt < kTries && still && !*chosen; ++attempt) {
        if (still->view()->window()->isVisible()) {
            still->hidePopup(); // the last try's pop-up, still open
            settle();
        }
        still->showPopup();
        QAbstractItemView* view = still->view();
        QWidget* popup = view->window();
        const QModelIndex index = view->model()->index(i, still->modelColumn(), view->rootIndex());
        const auto shown = [&] {
            if (!still || !popup->isVisible() || QApplication::activePopupWidget() != popup) {
                return false;
            }
            view->scrollTo(index);
            const QRect rect = view->visualRect(index);
            return !rect.isEmpty() && view->viewport()->rect().contains(rect.center());
        };
        if (!waitUntil(shown, 5000)) {
            continue;
        }
        const QPointF at = QRectF(view->visualRect(index)).center();
        const QPointF global = view->viewport()->mapToGlobal(at);
        QMouseEvent move(QEvent::MouseMove, at, global, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &move);
        QMouseEvent press(QEvent::MouseButtonPress, at, global, Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &press);
        QMouseEvent release(QEvent::MouseButtonRelease, at, global, Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &release);
        settle();
        if (!still) {
            *chosen = true; // the choice rebuilt the page, the list with it
        }
    }
    if (still && !*chosen && still->view()->window()->isVisible()) {
        still->hidePopup(); // every click missed: nothing was chosen
        settle();
    }
    QObject::disconnect(heard); // nothing to do if the list is gone
    return *chosen;
}

/// Lets the window work (a refresh, then its toolpath jobs) until no toolpath is being generated.
/// Flip on an axis with no pick (#161), on the setup selected (--select-setup): with the WCS
/// axes, then the stock axes, from X and Z picks and none made, Z's Flip is enabled, reverses Z
/// and Y and keeps X, and unflipped puts them back. The problems found, none when it works.
QStringList wcsFlipUnpickedCheck(ocam::gui::MainWindow& window) {
    using ocam::gui::test::MainWindowProbe;
    QStringList problems;
    const auto wait = [](int ms) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
    };
    MainWindowProbe probe(window);
    const ocam::Uuid id = probe.document()->project().setups.front().id;
    const auto setup = [&]() -> const ocam::document::Setup& {
        return *probe.document()->project().findSetup(id);
    };
    const QString xz =
        QCoreApplication::translate("ocam::gui::PropertyPanel", "X and Z from picks");
    struct Case {
        const char* what;
        QString combo, flip;
        std::function<ocam::Mat3()> axes;
        std::function<const std::optional<ocam::document::AxisPick>&()> z;
    };
    const auto wcsAxes = [&] {
        const ocam::document::Frame f = setup().wcs.normalized();
        ocam::Mat3 m;
        m << f.xAxis, f.yAxis(), f.zAxis;
        return m;
    };
    static const std::optional<ocam::document::AxisPick> none;
    const Case cases[] = {
        {"WCS", QStringLiteral("setupWcsAxes"), QStringLiteral("setupWcsFlipZ"), wcsAxes,
         [&]() -> const std::optional<ocam::document::AxisPick>& {
             return setup().orientation ? setup().orientation->z : none;
         }},
        {"stock", QStringLiteral("setupStockAxes"), QStringLiteral("setupStockAxisFlipZ"),
         [&] { return ocam::document::stockAxesOf(setup()); },
         [&]() -> const std::optional<ocam::document::AxisPick>& {
             return setup().stockAxes && setup().stockAxes->from ? setup().stockAxes->from->z
                                                                 : none;
         }},
    };
    for (const Case& c : cases) {
        auto* combo = window.findChild<QComboBox*>(c.combo);
        if (!combo) {
            problems << QStringLiteral("%1: no axes choice").arg(c.what);
            continue;
        }
        combo->setCurrentIndex(combo->findText(xz));
        wait(800);
        const ocam::Mat3 before = c.axes();
        auto* flip = window.findChild<QCheckBox*>(c.flip);
        if (!flip || !flip->isEnabled() || c.z()) {
            problems << QStringLiteral("%1: no enabled Flip for Z without a pick").arg(c.what);
            continue;
        }
        flip->click();
        wait(800);
        const ocam::Mat3 flipped = c.axes();
        std::printf("%s flipped: X %.3f %.3f %.3f, Z %.3f %.3f %.3f\n", c.what, flipped(0, 0),
                    flipped(1, 0), flipped(2, 0), flipped(0, 2), flipped(1, 2), flipped(2, 2));
        if (!flipped.col(0).isApprox(before.col(0), 1e-9) ||
            !flipped.col(1).isApprox(-before.col(1), 1e-9) ||
            !flipped.col(2).isApprox(-before.col(2), 1e-9)) {
            problems << QStringLiteral("%1: Flip did not reverse Z and Y and keep X").arg(c.what);
        }
        if (!c.z() || !c.z()->current || !c.z()->flip) {
            problems << QStringLiteral("%1: the flipped axis is not stored").arg(c.what);
        }
        flip = window.findChild<QCheckBox*>(c.flip); // the page was built again
        if (!flip || !flip->isChecked()) {
            problems << QStringLiteral("%1: Flip is not shown checked").arg(c.what);
            continue;
        }
        flip->click();
        wait(800);
        if (!c.axes().isApprox(before, 1e-9) || c.z()) {
            problems << QStringLiteral("%1: unflipping did not restore the axes").arg(c.what);
        }
    }
    return problems;
}

void settleToolpaths(ocam::gui::MainWindow& window) {
    do {
        for (int i = 0; i < 5; ++i) {
            QApplication::processEvents();
            QThread::msleep(10);
        }
    } while (MainWindowProbe(window).toolpathsBusy());
}

/// --stock-wait-test (#200): the first setup's first operation changes, then again while it is
/// generated. The setup's stock-dependent operations wait (their own state, an hourglass) until
/// the operations before them have their toolpaths, and the toolpaths are generated in setup
/// order, the waiting ones once each. 0 when so, 20 when not.
int stockWaitTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using State = ocam::gui::ProjectTree::OperationState;
    MainWindowProbe probe(window);
    settleToolpaths(window);
    const doc::Document& d = *probe.document();
    const doc::Setup& setup = d.project().setups.front();
    std::vector<ocam::Uuid> order;
    std::vector<ocam::Uuid> waiting;
    for (const doc::Operation& op : setup.operations) {
        if (!op.enabled) {
            continue;
        }
        order.push_back(op.id);
        if (order.size() > 1 && doc::dependsOnStockBefore(d, setup, op)) {
            waiting.push_back(op.id);
        }
    }
    if (order.size() < 2 || waiting.empty()) {
        std::fprintf(stderr, "the first setup has no operation that works on the stock\n");
        return 20;
    }
    const ocam::Uuid first = order.front();
    const auto deeper = [&](double by) {
        probe.modify("Deeper", [&](doc::Project& p) {
            doc::Operation& op = *p.findOperation(first);
            op.presetOverrides.axialDepth = op.presetOverrides.axialDepth.value_or(2.0) + by;
        });
    };
    deeper(0.25);
    QApplication::processEvents();
    QStringList problems;
    for (const ocam::Uuid& id : waiting) {
        if (probe.operationState(id) != static_cast<int>(State::WaitingForStock)) {
            problems << QStringLiteral("operation %1 does not wait for the stock after the edit")
                            .arg(QString::fromStdString(id.toString()));
        }
    }
    // The order the jobs ran in, one entry per job started; the edit again while the first one
    // runs.
    std::vector<ocam::Uuid> ran;
    const void* lastJob = nullptr;
    bool editedAgain = false;
    QElapsedTimer timer;
    timer.start();
    while (probe.toolpathsBusy() && timer.elapsed() < 240000) {
        const std::optional<ocam::Uuid> now = probe.generatingOperation();
        const void* job = probe.generatingJob();
        if (now && job && job != lastJob) {
            lastJob = job;
            ran.push_back(*now);
            const auto at = std::find(order.begin(), order.end(), *now);
            // Every operation before a waiting one has its toolpath when it starts.
            if (std::find(waiting.begin(), waiting.end(), *now) != waiting.end()) {
                for (auto before = order.begin(); before != at; ++before) {
                    if (!probe.toolpath(*before)) {
                        problems << QStringLiteral("a waiting operation started before the "
                                                   "operations before it were generated");
                    }
                }
            }
        }
        if (!editedAgain && now && *now == first) {
            editedAgain = true;
            deeper(0.25); // its result would be stale: it starts again, the rest wait on
            QApplication::processEvents();
            for (const ocam::Uuid& id : waiting) {
                if (probe.operationState(id) != static_cast<int>(State::WaitingForStock)) {
                    problems << QStringLiteral("a waiting operation stopped waiting on an edit");
                }
            }
        }
        QApplication::processEvents();
        QThread::msleep(2);
    }
    // In setup order (the first operation again after its edit), each waiting one once.
    std::vector<std::size_t> indices;
    for (const ocam::Uuid& id : ran) {
        indices.push_back(
            static_cast<std::size_t>(std::find(order.begin(), order.end(), id) - order.begin()));
    }
    std::printf("generated in order:");
    for (const std::size_t i : indices) {
        std::printf(" %zu", i);
    }
    std::printf("\n");
    std::fflush(stdout);
    for (std::size_t k = 1; k < indices.size(); ++k) {
        if (indices[k] < indices[k - 1] && !(indices[k] == 0 && k == 1)) {
            problems << QStringLiteral("generated out of setup order");
        }
    }
    for (const ocam::Uuid& id : waiting) {
        if (std::count(ran.begin(), ran.end(), id) != 1) {
            problems << QStringLiteral("a waiting operation was generated %1 times")
                            .arg(std::count(ran.begin(), ran.end(), id));
        }
        const int state = probe.operationState(id);
        if (state != static_cast<int>(State::Ready) && state != static_cast<int>(State::Warning)) {
            problems << QStringLiteral("a waiting operation has no toolpath in the end");
        }
    }
    if (!editedAgain) {
        problems << QStringLiteral("the first operation was not seen generating");
    }
    for (const QString& p : problems) {
        std::fprintf(stderr, "%s\n", qPrintable(p));
    }
    return problems.isEmpty() ? 0 : 20;
}

/// The operation selected (--select-operation), its setup's machine given flood, through spindle
/// and a group "Flood + TSC" of the two (DL-0116): the Cutting tab's Coolant list is off, the two
/// and the group by its name; choosing the group makes it the operation's own coolant and shows
/// Reset to preset, which takes it back to the preset's. A machine without the preset's coolant
/// shows it as not on the machine with the reason generation refuses it. 0 when so, 19 when not.
int coolantTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    const auto* tree = window.findChild<ocam::gui::ProjectTree*>();
    if (!panel || !tree) {
        std::fprintf(stderr, "no property panel\n");
        return 19;
    }
    auto* changing = const_cast<doc::Document*>(MainWindowProbe(window).document());
    const ocam::Uuid opId = tree->selection().id;
    const doc::Setup* setup = nullptr;
    if (!changing->project().findOperation(opId, &setup)) {
        std::fprintf(stderr, "no operation selected\n");
        return 19;
    }
    const std::string setupId = setup->id.toString();
    int failures = 0;
    auto fail = [&](const QString& what) {
        std::fprintf(stderr, "%s\n", qPrintable(what));
        ++failures;
    };
    auto settle = [&] {
        settleToolpaths(window);
        QApplication::processEvents();
    };
    auto listed = [&] {
        QStringList items;
        if (QComboBox* box = PropertyPanelProbe(*panel).coolant()) {
            for (int i = 0; i < box->count(); ++i) {
                items << box->itemData(i).toString() + QLatin1Char('=') + box->itemText(i);
            }
        }
        return items.join(QStringLiteral(", "));
    };
    auto overridden = [&]() -> std::optional<ocam::tooling::CoolantSet> {
        const doc::Operation* o = changing->project().findOperation(opId);
        return o ? o->presetOverrides.coolant : std::nullopt;
    };
    QComboBox* box = PropertyPanelProbe(*panel).coolant();
    if (!box) {
        std::fprintf(stderr, "the Cutting tab has no Coolant list\n");
        return 19;
    }
    const QString presetCoolant = box->currentData().toString();
    std::printf("preset's coolant: %s\n", qPrintable(presetCoolant));
    doc::commands::run(
        *changing, "setup.machine_coolant",
        {{"setup", setupId},
         {"coolants", {"flood", "through_tool"}},
         {"groups", ocam::Json::array(
                        {{{"name", "Flood + TSC"}, {"coolants", {"flood", "through_tool"}}}})}});
    settle();
    const QString want = QStringLiteral("off=Off, flood=Flood, through_tool=Through spindle, "
                                        "flood+through_tool=Flood + TSC");
    std::printf("listed: %s\n", qPrintable(listed()));
    if (listed() != want) {
        fail(QStringLiteral("the list is not the machine's options: want ") + want);
    }
    box = PropertyPanelProbe(*panel).coolant();
    if (box) {
        box->setCurrentIndex(box->findData(QStringLiteral("flood+through_tool")));
    }
    settle();
    const ocam::tooling::CoolantSet group{ocam::tooling::Coolant::Flood,
                                          ocam::tooling::Coolant::ThroughTool};
    box = PropertyPanelProbe(*panel).coolant();
    if (overridden() != std::optional(group)) {
        fail(QStringLiteral("choosing the group did not make it the operation's coolant"));
    }
    if (!box || box->currentText() != QStringLiteral("Flood + TSC")) {
        fail(QStringLiteral("the list does not show the group's name"));
    }
    if (!PropertyPanelProbe(*panel).presetResetShown()) {
        fail(QStringLiteral("no Reset to preset for the operation's own coolant"));
    }
    PropertyPanelProbe(*panel).resetToPreset();
    settle();
    box = PropertyPanelProbe(*panel).coolant();
    if (overridden()) {
        fail(QStringLiteral("Reset to preset left the operation's coolant"));
    }
    if (!box || box->currentData().toString() != presetCoolant) {
        fail(QStringLiteral("after Reset to preset the list does not show the preset's coolant"));
    }
    // A machine without the preset's coolant: shown, with the reason generation refuses it.
    const std::optional<ocam::tooling::CoolantSet> preset =
        ocam::tooling::parseCoolantSet(presetCoolant.toStdString());
    if (preset && !preset->off() && !preset->contains(ocam::tooling::Coolant::Vacuum)) {
        doc::commands::run(
            *changing, "setup.machine_coolant",
            {{"setup", setupId}, {"coolants", {"vacuum"}}, {"groups", ocam::Json::array()}});
        settle();
        box = PropertyPanelProbe(*panel).coolant();
        const QString problem = PropertyPanelProbe(*panel).coolantProblem();
        std::printf("not on the machine: \"%s\"; %s\n",
                    box ? qPrintable(box->currentText()) : "no list", qPrintable(problem));
        if (!box || !box->currentText().endsWith(QStringLiteral("(not on this machine)"))) {
            fail(QStringLiteral("the list does not say the coolant is not on the machine"));
        }
        if (!problem.contains(QStringLiteral("does not have"))) {
            fail(QStringLiteral("no reason under the list"));
        }
    } else {
        fail(QStringLiteral("the preset's coolant is off or has vacuum: pick another operation"));
    }
    std::fflush(stdout);
    return failures == 0 ? 0 : 19;
}

/// The drilling operation selected (--select-operation): on its Geometry tab, "Select all holes
/// of the same size" is a box with its text beside it in a label that wraps. The label follows
/// the box's enabled state, a click on it ticks the box, and the page goes away (another
/// operation selected) with the box destroyed before its label: the label watches the box's
/// events while the box is destroyed (a sanitizer build checks that). 0 when so, 21 when not.
int checkBoxTextTest(ocam::gui::MainWindow& window) {
    int failures = 0;
    auto fail = [&](const char* what) {
        std::fprintf(stderr, "%s\n", what);
        ++failures;
    };
    showOperationTab(window, QStringLiteral("geometry"));
    auto* box = window.findChild<QCheckBox*>(QStringLiteral("geometrySameSizeHoles"));
    QLabel* text = nullptr;
    if (box && box->parentWidget()) {
        for (auto* label : box->parentWidget()->findChildren<QLabel*>()) {
            if (!box->accessibleName().isEmpty() && label->text() == box->accessibleName()) {
                text = label;
            }
        }
    }
    if (!box || !text) {
        std::fprintf(stderr, "no same-size box with its text beside it\n");
        return 21;
    }
    box->setEnabled(false);
    if (text->isEnabled()) {
        fail("the text stays enabled with the box disabled");
    }
    box->setEnabled(true);
    if (!text->isEnabled()) {
        fail("the text stays disabled with the box enabled");
    }
    const bool was = box->isChecked();
    const QPointF at = QRectF(text->rect()).center();
    const QPointF global = text->mapToGlobal(at);
    QMouseEvent press(QEvent::MouseButtonPress, at, global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(text, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, global, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(text, &release);
    if (box->isChecked() == was) {
        fail("a click on the text does not tick the box");
    }
    box->setChecked(was);
    const QPointer<QCheckBox> boxGone(box);
    const QPointer<QLabel> textGone(text);
    MainWindowProbe(window).selectOperation(1);
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    if (boxGone || textGone) {
        fail("the page's box and text are still there after another operation is selected");
    }
    std::fflush(stdout);
    return failures == 0 ? 0 : 21;
}

/// The tapping operation selected (--select-operation): its Cutting tab's Feed row shows the
/// feed the posted G84 block's F is, with the pitch and the spindle speed it comes from (#87),
/// and follows a new spindle speed. 0 when it does, 18 when not.
int tappingFeedTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    const auto* tree = window.findChild<ocam::gui::ProjectTree*>();
    if (!panel || !tree) {
        std::fprintf(stderr, "no property panel\n");
        return 18;
    }
    const ocam::Uuid opId = tree->selection().id;
    // The F of the first tapping cycle the setup's own post writes.
    auto postedF = [&]() -> QString {
        const doc::Document& d = *MainWindowProbe(window).document();
        const doc::Setup* setup = nullptr;
        if (!d.project().findOperation(opId, &setup)) {
            return QStringLiteral("no operation");
        }
        ocam::CancelToken cancel;
        ocam::NullProgress progress;
        const doc::PostOutput out =
            doc::postSetup(d, setup->id, doc::machineFor(d.project(), *setup), cancel, progress);
        if (!out.ok()) {
            return QStringLiteral("not posted: ") + QString::fromStdString(out.errors.front());
        }
        static const QRegularExpression g84(QStringLiteral("G84\\b[^\\n]*\\bF([0-9.]+)"));
        const QRegularExpressionMatch m = g84.match(QString::fromStdString(out.gcode));
        return m.hasMatch() ? m.captured(1) : QStringLiteral("no G84 with an F");
    };
    int failures = 0;
    // The row's feed (its first number) is the posted F, and it shows the speed.
    auto check = [&](const char* when, const QString& rpm) {
        settleToolpaths(window);
        const QString shown = PropertyPanelProbe(*panel).tappingFeed();
        const QString posted = postedF();
        std::printf("%s: shown \"%s\", posted F%s\n", when, qPrintable(shown), qPrintable(posted));
        std::fflush(stdout);
        bool numbers = false;
        const double feed = shown.section(QLatin1Char(' '), 0, 0).toDouble(&numbers);
        bool postedNumber = false;
        const double f = posted.toDouble(&postedNumber);
        if (!numbers || !postedNumber || std::abs(feed - f) > 1e-9 ||
            !shown.contains(QStringLiteral(" mm/min (1.5 mm pitch × ")) ||
            (!rpm.isEmpty() &&
             !shown.contains(QStringLiteral("× ") + rpm + QStringLiteral(" rpm")))) {
            std::fprintf(stderr, "%s: the Feed row is not the posted F\n", when);
            ++failures;
        }
    };
    check("as saved", QString());
    // A new spindle speed: the page is drawn again with the feed at it.
    auto* speed = panel->findChild<QDoubleSpinBox*>(QStringLiteral("spindleRpm"));
    if (!speed) {
        std::fprintf(stderr, "no spindle speed on the page\n");
        return 18;
    }
    speed->setValue(400.0);
    check("at 400 rpm", QStringLiteral("400"));
    return failures == 0 ? 0 : 18;
}

/// Every row of the list against the toolpath: in its order, with its numbers and its feeds.
QString checkToolpathRows(const ocam::gui::ToolpathDataModel& model,
                          const ocam::toolpath::Toolpath& path, const QString& expect) {
    using Model = ocam::gui::ToolpathDataModel;
    using ocam::toolpath::MoveKind;
    if (model.rowCount() != static_cast<int>(path.moves.size())) {
        return QStringLiteral("%1 rows for %2 moves").arg(model.rowCount()).arg(path.moves.size());
    }
    const ocam::LengthUnit unit = model.unit();
    const double shownTo = 0.51 * std::pow(10.0, -ocam::gui::lengthDecimals(unit));
    bool expected = false;
    for (int row = 0; row < model.rowCount(); ++row) {
        const ocam::toolpath::Move& m = path.moves[static_cast<std::size_t>(row)];
        auto wrong = [&](const char* what) {
            return QStringLiteral("move %1: %2").arg(row + 1).arg(QLatin1String(what));
        };
        auto same = [&](Model::Column column, double value) {
            return std::abs(model.text(row, column).toDouble() - value) <= shownTo;
        };
        if (model.text(row, Model::Number).toInt() != row + 1) {
            return wrong("number");
        }
        if (!same(Model::X, ocam::fromMm(m.end.x(), unit)) ||
            !same(Model::Y, ocam::fromMm(m.end.y(), unit)) ||
            !same(Model::Z, ocam::fromMm(m.end.z(), unit))) {
            return wrong("position");
        }
        const QString type = model.text(row, Model::Type);
        expected = expected || type.contains(expect);
        if (m.kind == MoveKind::Rapid || m.kind == MoveKind::Dwell) {
            if (!model.text(row, Model::Feed).isEmpty()) {
                return wrong("a feed on a move without one");
            }
        } else {
            const double feed = m.kind == MoveKind::Cycle
                                    ? path.cycles.at(static_cast<std::size_t>(m.cycle)).feedRate
                                    : m.feedRate;
            if (model.text(row, Model::Feed).isEmpty() ||
                !same(Model::Feed, ocam::mmPerSecToFeedPerMin(feed, unit))) {
                return wrong("feed");
            }
        }
        if (m.isArc() != !model.text(row, Model::Radius).isEmpty() ||
            (m.isArc() && (!same(Model::CenterX, ocam::fromMm(m.center.x(), unit)) ||
                           !same(Model::CenterY, ocam::fromMm(m.center.y(), unit)) ||
                           !same(Model::CenterZ, ocam::fromMm(m.center.z(), unit))))) {
            return wrong("arc");
        }
        if (m.kind == MoveKind::Cycle &&
            (!type.endsWith(QLatin1String("cycle")) ||
             !model.text(row, Model::Details).contains(QLatin1String("Bottom")))) {
            return wrong("cycle");
        }
    }
    return expected ? QString() : QStringLiteral("no %1 move listed").arg(expect);
}

/// Show Toolpath Data, from the menu to the list; the exit code of the test.
/// The project tree, the operation's tool picker, the tool library window and F5, with operation
/// 1 of the first setup selected (--project-view-test). Saves the tool library window to `png`.
/// Simulates, then exits 0 when all hold (12 otherwise).
void projectViewTest(ocam::gui::MainWindow& window, const QString& png) {
    int failures = 0;
    auto fail = [&](const QString& why) {
        std::fprintf(stderr, "%s\n", qPrintable(why));
        ++failures;
    };
    settleToolpaths(window);
    MainWindowProbe(window).selectOperation(1);
    QApplication::processEvents();
    const ocam::document::Project& p = MainWindowProbe(window).document()->project();
    const auto* tree = window.findChild<ocam::gui::ProjectTree*>();
    const ocam::document::Operation* op = tree ? p.findOperation(tree->selection().id) : nullptr;
    const QTreeWidgetItem* item = tree ? tree->currentItem() : nullptr;
    if (!op || !item) {
        fail(QStringLiteral("no operation selected"));
    } else {
        // "Pocket (1:01)": the name and the estimated time; the details only the tool.
        const QRegularExpression timed(
            QRegularExpression::escape(QString::fromStdString(op->name)) +
            QStringLiteral(R"( \(\d+:\d\d\)$)"));
        if (!timed.match(item->text(0)).hasMatch()) {
            fail(QStringLiteral("the tree shows \"%1\", not the name and time").arg(item->text(0)));
        }
        // The setup: its name and its operations' total time, then how far its in-process stock
        // has got while it is computed in the background (#251: " · stock 1/3").
        const QTreeWidgetItem* setupItem = item->parent();
        const ocam::document::Setup* owner = nullptr;
        p.findOperation(op->id, &owner);
        const QRegularExpression total(
            QRegularExpression::escape(owner ? QString::fromStdString(owner->name) : QString()) +
            QStringLiteral(R"( \(\d+:\d\d\)( · stock \d+/\d+)?$)"));
        if (!setupItem || !total.match(setupItem->text(0)).hasMatch()) {
            fail(QStringLiteral("the setup shows \"%1\", not the name and total time")
                     .arg(setupItem ? setupItem->text(0) : QString()));
        }
        // Its total counts its program's tool changes, over the operations with a time (#172):
        // the hover says how many, at the machine's tool change time.
        if (setupItem && owner) {
            QStringList timedNames;
            for (int i = 0; i < setupItem->childCount(); ++i) {
                timedNames << setupItem->child(i)->text(0);
            }
            const auto hasTime = [&](const ocam::document::Operation& o) {
                const QRegularExpression line(
                    QRegularExpression::escape(QString::fromStdString(o.name)) +
                    QStringLiteral(R"( \(\d+:\d\d\)$)"));
                return std::ranges::any_of(
                    timedNames, [&](const QString& text) { return line.match(text).hasMatch(); });
            };
            const ocam::document::ToolChangeEstimate changes =
                ocam::document::toolChangeEstimate(p, *owner, hasTime);
            const QString want = QStringLiteral("Tool changes: %1 × %2 = %3")
                                     .arg(changes.count)
                                     .arg(ocam::gui::formatRunTime(changes.each),
                                          ocam::gui::formatRunTime(changes.total()));
            if (changes.total() <= 0.0) {
                fail(QStringLiteral("the setup's machine takes no time for its tool changes"));
            } else if (!setupItem->toolTip(0).contains(want)) {
                fail(QStringLiteral("the setup's tooltip lacks \"%1\": %2")
                         .arg(want, setupItem->toolTip(0)));
            }
            // The total is the operations' and the tool changes' (each rounded to a second).
            const auto seconds = [](const QString& text, const QString& label) {
                const QRegularExpression time(QRegularExpression::escape(label) +
                                              QStringLiteral(R"(: (\d+):(\d\d))"));
                const QRegularExpressionMatch m = time.match(text);
                return m.hasMatch() ? m.captured(1).toInt() * 60 + m.captured(2).toInt() : -1;
            };
            const int all = seconds(setupItem->toolTip(0), QStringLiteral("the setup"));
            const int operations = seconds(setupItem->toolTip(0), QStringLiteral("Operations"));
            if (all < 0 || operations < 0 || std::abs(all - operations - changes.total()) > 1.0) {
                fail(QStringLiteral("the setup's total is not its operations' and tool "
                                    "changes': ") +
                     setupItem->toolTip(0));
            }
        }
        const ocam::tooling::Tool* tool = op->toolId ? p.tools.findTool(*op->toolId) : nullptr;
        if (!tool || item->text(1) != QStringLiteral("T%1").arg(tool->number)) {
            fail(QStringLiteral("the details show \"%1\", not the tool").arg(item->text(1)));
        }
    }
    // The operation's page: no toolpath line; the picker lists the project's tools only, after
    // the entry that opens the tool library.
    if (window.findChild<QLabel*>(QStringLiteral("toolpathStatus"))) {
        fail(QStringLiteral("the operation page still shows the toolpath line"));
    }
    const auto* picker = window.findChild<QComboBox*>(QStringLiteral("operationTool"));
    if (!picker || !picker->itemText(0).startsWith(QStringLiteral("Select from library"))) {
        fail(QStringLiteral("the tool picker does not start with Select from library"));
    } else {
        for (int i = 1; i < picker->count(); ++i) {
            const auto id = ocam::Uuid::parse(picker->itemData(i).toString().toStdString());
            if (id && !p.tools.findTool(*id)) {
                fail(QStringLiteral("the picker lists %1, not a project tool")
                         .arg(picker->itemText(i)));
            }
        }
    }
    // Project Tools opens the one tool library window, the project's tools shown, the project
    // listed first.
    bool opened = false;
    QTimer::singleShot(300, &window, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        const auto* list =
            dialog ? dialog->findChild<QTreeWidget*>(QStringLiteral("toolLibraryList")) : nullptr;
        opened = list != nullptr;
        if (!list || list->topLevelItemCount() < 1 ||
            list->topLevelItem(0)->data(0, Qt::UserRole).toString() != QStringLiteral("project") ||
            list->currentItem() != list->topLevelItem(0) ||
            !dialog->findChild<ocam::gui::ToolLibraryDialog*>()) {
            fail(QStringLiteral("the tool library window does not show the project's tools"));
        }
        if (dialog) {
            if (!dialog->grab().save(png)) {
                fail(QStringLiteral("the tool library window could not be saved to ") + png);
            }
            dialog->reject();
        }
    });
    window.commands().find(QStringLiteral("tools.projectTools"))->action->trigger();
    if (!opened) {
        fail(QStringLiteral("Project Tools opened no tool library window"));
    }
    // F5 with the operation selected: the simulation opens at its start.
    MainWindowProbe(window).selectOperation(1);
    window.commands().find(QStringLiteral("setup.simulate"))->action->trigger();
    auto* poll = new QTimer(&window);
    QObject::connect(poll, &QTimer::timeout, &window, [&window, poll, failures]() mutable {
        if (MainWindowProbe(window).simulationBusy()) {
            return;
        }
        poll->stop();
        const auto at = SimulationPanelProbe(*MainWindowProbe(window).simulationPanel()).position();
        std::printf("simulation opens at %d:%zu\n", at.first, at.second);
        std::fflush(stdout);
        if (at.first != 1 || at.second != 0) {
            std::fprintf(stderr, "not at the start of the selected operation\n");
            ++failures;
        }
        QApplication::exit(failures == 0 ? 0 : 12);
    });
    poll->start(100);
}

/// Chooses a tool for operation 1 of the first setup from the library `lib`, as the operation's
/// tool picker does (--choose-tool-test, #43): the window's Select button is blue (primary) and
/// the default, left of Close in the bottom right, enabled with the library shown, and the
/// library's own copy button is not shown. Saves the window to `png`, selects tool 1 and presses
/// Select: the operation uses that tool then, with its first preset. Chosen again with the tool's
/// second preset highlighted, the operation uses that preset (#181). Returns 0 when all hold, 12
/// otherwise.
/// The window's last edit, made by commands (ADR-0010): Undo puts `before` back exactly and Redo
/// the edit; false otherwise.
bool undoesExactly(ocam::gui::MainWindow& window, const ocam::document::Project& before) {
    const ocam::document::Project after = MainWindowProbe(window).document()->project();
    MainWindowProbe(window).undo();
    QApplication::processEvents();
    const bool undone = MainWindowProbe(window).document()->project() == before;
    MainWindowProbe(window).redo();
    QApplication::processEvents();
    return undone && MainWindowProbe(window).document()->project() == after;
}

int chooseToolTest(ocam::gui::MainWindow& window, const QString& png, const QString& lib) {
    int failures = 0;
    auto fail = [&](const QString& why) {
        std::fprintf(stderr, "%s\n", qPrintable(why));
        ++failures;
    };
    const std::filesystem::path libFile(lib.toStdU16String());
    ocam::tooling::ToolLibrary library;
    try {
        library = ocam::tooling::loadToolLibrary(libFile);
    } catch (const ocam::Error& e) {
        fail(QStringLiteral("the tool library cannot be read: ") + QString::fromUtf8(e.what()));
        return 12;
    }
    const ocam::tooling::Tool* wanted = library.tools.empty() ? nullptr : &library.tools.front();
    if (!wanted) {
        fail(QStringLiteral("the tool library has no tools"));
        return 12;
    }
    ocam::gui::ToolLibraries::add(libFile);
    ocam::gui::ToolLibraries::setDefaultFile(libFile);
    settleToolpaths(window);
    MainWindowProbe(window).selectOperation(1);
    QApplication::processEvents();
    const auto* tree = window.findChild<ocam::gui::ProjectTree*>();
    const ocam::Uuid opId = tree ? tree->selection().id : ocam::Uuid();
    if (!tree || !MainWindowProbe(window).document()->project().findOperation(opId)) {
        fail(QStringLiteral("no operation selected"));
        return 12;
    }
    if (wanted->presets.size() < 2) {
        fail(
            QStringLiteral("the library's tool %1 has fewer than two presets").arg(wanted->number));
        return 12;
    }
    // Opens the window from the operation, selects the tool, highlights preset `presetRow` (none
    // when -1) and presses Select. The first time it also checks the window's buttons and saves
    // it.
    const auto choose = [&](int presetRow, bool look) {
        bool opened = false;
        QTimer::singleShot(300, &window, [&, presetRow, look] {
            auto* dialog =
                qobject_cast<ocam::gui::ToolLibrariesDialog*>(QApplication::activeModalWidget());
            opened = dialog != nullptr;
            if (!dialog) {
                return;
            }
            auto* select = dialog->findChild<QPushButton*>(QStringLiteral("toolLibrarySelect"));
            if (look) {
                QPushButton* close = nullptr;
                for (auto* b : dialog->findChildren<QPushButton*>()) {
                    if (b->isVisible() && b->text() == QStringLiteral("Close")) {
                        close = b;
                    }
                    if (b->isVisible() &&
                        (b->text() == QStringLiteral("Use for the operation") ||
                         b->text() == QStringLiteral("Copy selected to project"))) {
                        fail(QStringLiteral("the library still shows \"%1\"").arg(b->text()));
                    }
                }
                if (!select || !select->isVisible() || select->text() != QStringLiteral("Select")) {
                    fail(QStringLiteral("the window has no Select button"));
                } else {
                    if (!select->isEnabled()) {
                        fail(QStringLiteral("Select is disabled with a library shown"));
                    }
                    if (!select->isDefault() || !select->property("ocamPrimary").toBool()) {
                        fail(QStringLiteral("Select is not the primary (blue) default button"));
                    }
                    // Blue: the button's middle is closer to the accent than to the window colour.
                    const QImage drawn = select->grab().toImage();
                    const QColor middle =
                        drawn.pixelColor(drawn.width() / 2, 3 * drawn.height() / 4);
                    const QColor accent = ocam::gui::currentTheme().accent;
                    if (std::abs(middle.blue() - accent.blue()) > 40 ||
                        std::abs(middle.red() - accent.red()) > 40) {
                        fail(QStringLiteral("Select is drawn %1, not the accent %2")
                                 .arg(middle.name(), accent.name()));
                    }
                }
                if (!close) {
                    fail(QStringLiteral("the window has no Close button"));
                } else if (select) {
                    const QRect s(select->mapTo(dialog, QPoint(0, 0)), select->size());
                    const QRect c(close->mapTo(dialog, QPoint(0, 0)), close->size());
                    if (s.center().y() != c.center().y() || s.right() >= c.left() ||
                        c.right() < dialog->width() - 40 || c.bottom() < dialog->height() - 40) {
                        fail(QStringLiteral("Select is not left of Close in the bottom right"));
                    }
                }
            }
            auto* editor = dialog->findChild<ocam::gui::ToolLibraryDialog*>();
            if (!editor || !ocam::gui::test::ToolLibraryDialogProbe(*editor).selectToolNumber(
                               wanted->number)) {
                fail(
                    QStringLiteral("the library's tool %1 cannot be selected").arg(wanted->number));
            } else if (presetRow >= 0 &&
                       !ocam::gui::test::ToolLibraryDialogProbe(*editor).highlightPreset(
                           presetRow)) {
                fail(QStringLiteral("the tool's preset %1 cannot be highlighted")
                         .arg(presetRow + 1));
            }
            QApplication::processEvents();
            if (look && !dialog->grab().save(png)) {
                fail(QStringLiteral("the tool library window could not be saved to ") + png);
            }
            if (select && select->isEnabled()) {
                select->click(); // the window closes once the operation has the tool
            }
            QTimer::singleShot(2000, dialog,
                               [dialog] { dialog->reject(); }); // not closed: fail below
        });
        const ocam::document::Project beforeChoice = MainWindowProbe(window).document()->project();
        MainWindowProbe(window).chooseLibraryTool(opId);
        if (!opened) {
            fail(QStringLiteral("no tool library window opened"));
        }
        const ocam::document::Project& p = MainWindowProbe(window).document()->project();
        const ocam::document::Operation* op = p.findOperation(opId);
        const ocam::tooling::Tool* used =
            op && op->toolId ? p.tools.findTool(*op->toolId) : nullptr;
        if (!used || used->name != wanted->name) {
            fail(QStringLiteral("the operation uses %1, not %2")
                     .arg(used ? QString::fromStdString(used->name) : QStringLiteral("no tool"),
                          QString::fromStdString(wanted->name)));
        }
        // The preset highlighted when Select was pressed; the tool's first with none (#181).
        const auto& expected = wanted->presets[static_cast<std::size_t>(std::max(0, presetRow))];
        const ocam::tooling::CuttingPreset* got =
            used && op->presetId ? used->findPreset(*op->presetId) : nullptr;
        if (!got || got->id != expected.id) {
            fail(QStringLiteral("highlighted preset %1: the operation uses preset %2, not %3")
                     .arg(presetRow + 1)
                     .arg(got ? QString::fromStdString(got->name) : QStringLiteral("none"),
                          QString::fromStdString(expected.name)));
        }
        if (!undoesExactly(window, beforeChoice)) {
            fail(QStringLiteral("Undo and Redo of the tool chosen do not give the projects back"));
        }
    };
    choose(-1, true); // no preset highlighted: the first
    choose(1, false); // the second preset highlighted: that one
    std::printf("choose tool: %s\n", failures == 0 ? "ok" : "failed");
    std::fflush(stdout);
    return failures == 0 ? 0 : 12;
}

int toolpathDataTest(ocam::gui::MainWindow& window, const QString& png, const QString& expect) {
    auto fail = [](const QString& why) {
        std::fprintf(stderr, "%s\n", qPrintable(why));
        return 1;
    };
    settleToolpaths(window);
    if (!chooseFromTreeMenu(window, QStringLiteral("showToolpathData"))) {
        return fail(QStringLiteral("the operation's menu has no Show Toolpath Data"));
    }
    QPointer dialog = window.findChild<ocam::gui::ToolpathDataDialog*>();
    if (!dialog || !dialog->isVisible()) {
        return fail(QStringLiteral("no window opened"));
    }
    if (expect == QLatin1String("refused")) {
        if (!dialog->message().contains(QLatin1String("could not be generated")) ||
            dialog->table()->isVisible()) {
            return fail(QStringLiteral("not told why: ") + dialog->message());
        }
    } else {
        const auto* tree = window.findChild<ocam::gui::ProjectTree*>();
        const ocam::document::Document& doc = *MainWindowProbe(window).document();
        const ocam::document::Setup* setup = nullptr;
        const ocam::document::Operation* op =
            doc.project().findOperation(tree->selection().id, &setup);
        ocam::CancelToken cancel;
        ocam::NullProgress progress;
        const auto path = ocam::document::cachedToolpath(doc, *setup, *op, cancel, progress);
        if (!dialog->message().isEmpty() || !dialog->model()->path() ||
            !(*dialog->model()->path() == *path)) {
            return fail(QStringLiteral("not the operation's toolpath: ") + dialog->message());
        }
        if (const QString wrong = checkToolpathRows(*dialog->model(), *path, expect);
            !wrong.isEmpty()) {
            return fail(wrong);
        }
        // Choosing it again raises the same window.
        if (!chooseFromTreeMenu(window, QStringLiteral("showToolpathData")) ||
            window.findChildren<ocam::gui::ToolpathDataDialog*>().size() != 1) {
            return fail(QStringLiteral("a second window"));
        }
        // Disabled there is nothing to list, and the window says so; enabled again, the moves
        // come back.
        if (!chooseFromTreeMenu(window, QStringLiteral("operationEnabled"))) {
            return fail(QStringLiteral("the operation's menu has no Enabled"));
        }
        settleToolpaths(window);
        if (!dialog->message().contains(QLatin1String("disabled")) ||
            dialog->model()->rowCount() != 0) {
            return fail(QStringLiteral("disabled: ") + dialog->message());
        }
        if (!chooseFromTreeMenu(window, QStringLiteral("operationEnabled"))) {
            return fail(QStringLiteral("the operation's menu has no Enabled"));
        }
        // It says so while generating, if the generation takes long enough to be seen.
        bool generating = false;
        for (int i = 0; i < 50 || MainWindowProbe(window).toolpathsBusy(); ++i) {
            QApplication::processEvents();
            generating = generating || dialog->message().contains(QLatin1String("Generating"));
            QThread::msleep(1);
        }
        std::printf("generating shown: %s\n", generating ? "yes" : "no");
        std::fflush(stdout);
        if (dialog->model()->rowCount() != static_cast<int>(path->moves.size())) {
            return fail(QStringLiteral("enabled: ") + dialog->message());
        }
    }
    QApplication::processEvents();
    if (!dialog->grab().save(png)) {
        return 4;
    }
    // Without its operation the window closes.
    const ocam::gui::Command* remove = window.commands().find(QStringLiteral("edit.delete"));
    if (!remove) {
        return fail(QStringLiteral("no delete command"));
    }
    remove->action->trigger();
    settleToolpaths(window);
    return dialog && dialog->isVisible() ? fail(QStringLiteral("still open without its operation"))
                                         : 0;
}

/// Waits `ms` while the window works (the view's animations run).
void waitFor(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}

/// --tool-picks-holes-test (#182), on the holes project with --tool-library <lib> (its tool 6 a
/// drill): a tool chosen for a hole operation that has holes (its Tool list, then Select from
/// library) leaves the page on Cutting, not picking; for a new drilling operation (no holes) it
/// shows the Geometry tab with its holes being picked, both ways. Saves the Properties panel
/// while a new operation's holes are picked to `png` (the same-size check boxes, #182).
/// Returns 0 when all hold, 16 otherwise.
int toolPicksHolesTest(ocam::gui::MainWindow& window, const QString& png, const QString& lib) {
    using ocam::gui::test::PropertyPanelProbe;
    int failures = 0;
    auto fail = [&](const QString& why) {
        std::fprintf(stderr, "%s\n", qPrintable(why));
        ++failures;
    };
    ocam::gui::PropertyPanel* panel = MainWindowProbe(window).propertyPanel();
    const auto* tree = window.findChild<ocam::gui::ProjectTree*>();
    if (!panel || !tree) {
        fail(QStringLiteral("no property panel"));
        return 16;
    }
    const auto project = [&]() -> const ocam::document::Project& {
        return MainWindowProbe(window).document()->project();
    };
    const auto shownTab = [&]() -> QString {
        const auto* tabs = window.findChild<QTabWidget*>(QStringLiteral("operationTabs"));
        const QWidget* tab = tabs ? tabs->currentWidget() : nullptr;
        return tab ? tab->objectName().mid(4) : QStringLiteral("no tab");
    };
    // The page as it is once the edit's redraw has run.
    const auto settle = [] {
        waitFor(300);
    };
    // Chooses (none), then the tool `tool` in the operation's Tool list, as the user does.
    const auto chooseInList = [&](const ocam::Uuid& tool) {
        for (const QVariant& data :
             {QVariant(), QVariant(QString::fromStdString(tool.toString()))}) {
            auto* picker = window.findChild<QComboBox*>(QStringLiteral("operationTool"));
            const int index = picker ? (data.isValid() ? picker->findData(data)
                                                       : picker->findText(QStringLiteral("(none)")))
                                     : -1;
            if (index < 0) {
                fail(QStringLiteral("the Tool list has no %1")
                         .arg(data.isValid() ? data.toString() : QStringLiteral("(none)")));
                return;
            }
            picker->setCurrentIndex(index);
            settle();
        }
    };
    // Chooses the library's tool 6 for the operation, as Select from library… then Select do.
    const std::filesystem::path libFile(lib.toStdU16String());
    ocam::gui::ToolLibraries::add(libFile);
    ocam::gui::ToolLibraries::setDefaultFile(libFile);
    const auto chooseFromLibrary = [&](const ocam::Uuid& opId) {
        bool chosen = false;
        QTimer::singleShot(300, &window, [&] {
            auto* dialog =
                qobject_cast<ocam::gui::ToolLibrariesDialog*>(QApplication::activeModalWidget());
            auto* editor = dialog ? dialog->findChild<ocam::gui::ToolLibraryDialog*>() : nullptr;
            auto* select =
                dialog ? dialog->findChild<QPushButton*>(QStringLiteral("toolLibrarySelect"))
                       : nullptr;
            if (!editor || !select ||
                !ocam::gui::test::ToolLibraryDialogProbe(*editor).selectToolNumber(6)) {
                if (dialog) {
                    dialog->reject();
                }
                return;
            }
            QApplication::processEvents();
            chosen = select->isEnabled();
            select->click(); // the window closes once the operation has the tool
            QTimer::singleShot(2000, dialog, [dialog] { dialog->reject(); });
        });
        MainWindowProbe(window).chooseLibraryTool(opId);
        if (!chosen) {
            fail(QStringLiteral("the library's tool 6 could not be chosen"));
        }
        settle();
    };
    // Where the page is, and what is picked: `geometry` and picking `opId`'s holes, or Cutting
    // and nothing picked.
    const auto expectPage = [&](const char* when, const ocam::Uuid& opId, bool geometry) {
        const std::optional<ocam::Uuid> picking = PropertyPanelProbe(*panel).geometryPicking();
        std::printf("%s: %s tab, %s\n", when, qPrintable(shownTab()),
                    picking ? (*picking == opId ? "picking its holes" : "picking another")
                            : "not picking");
        std::fflush(stdout);
        if (geometry ? (shownTab() != QStringLiteral("geometry") || picking != opId)
                     : (shownTab() != QStringLiteral("cutting") || picking.has_value())) {
            fail(QStringLiteral("%1: not %2")
                     .arg(QString::fromUtf8(when), geometry ? QStringLiteral("picking on Geometry")
                                                            : QStringLiteral("on Cutting")));
        }
    };
    // A new drilling operation, selected; its id.
    const auto addDrill = [&]() -> std::optional<ocam::Uuid> {
        const auto* add = window.commands().find(QStringLiteral("operation.drill"));
        if (!add) {
            fail(QStringLiteral("no command to add a drilling operation"));
            return std::nullopt;
        }
        add->action->trigger();
        settle();
        const ocam::document::Operation* op = project().findOperation(tree->selection().id);
        if (!op || op->type != "drill" || !op->geometry.empty()) {
            fail(QStringLiteral("no new drilling operation without holes is selected"));
            return std::nullopt;
        }
        return op->id;
    };

    // The drilling operation that has its holes: a tool chosen leaves it on Cutting.
    MainWindowProbe(window).selectOperation(0);
    settle();
    const ocam::document::Operation* drilled = project().findOperation(tree->selection().id);
    if (!drilled || drilled->geometry.empty() || !drilled->toolId) {
        fail(QStringLiteral("operation 0 is not a drilling operation with a tool and holes"));
        return 16;
    }
    const ocam::Uuid drilledId = drilled->id;
    const ocam::Uuid drill = *drilled->toolId;
    showOperationTab(window, QStringLiteral("cutting"));
    chooseInList(drill);
    expectPage("with holes, Tool list", drilledId, false);
    chooseFromLibrary(drilledId);
    expectPage("with holes, library", drilledId, false);

    // A new one: its holes are picked next, as Select on its Geometry tab does.
    if (const auto added = addDrill()) {
        showOperationTab(window, QStringLiteral("cutting"));
        chooseInList(drill);
        expectPage("new, Tool list", *added, true);
        auto* dock = window.findChild<QDockWidget*>(QStringLiteral("propertiesDock"));
        if (!(dock ? static_cast<QWidget*>(dock) : panel)->grab().save(png)) {
            fail(QStringLiteral("the panel could not be saved to ") + png);
        }
        panel->stopGeometryPick();
        settle();
    }
    if (const auto added = addDrill()) {
        showOperationTab(window, QStringLiteral("cutting"));
        chooseFromLibrary(*added);
        expectPage("new, library", *added, true);
    }
    std::printf("tool picks holes: %s\n", failures == 0 ? "ok" : "failed");
    std::fflush(stdout);
    return failures == 0 ? 0 : 16;
}

/// The workholding dialog (DL-0078) on the chuck project, its chuck given a jaw mount and jaw sets,
/// with a changed copy of the chuck in the (throwaway) library: the lists say what is where, Update
/// from library takes the library's copy, a jaw set is chosen; Cancel leaves the project as it was
/// and OK takes it as one undo step. The exit code of the test.
int workholdingSetupTestRun(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    auto* changing = const_cast<doc::Document*>(MainWindowProbe(window).document());
    ocam::Uuid chuckId;
    ocam::Uuid hardId;
    ::ocam::test::edit(*changing).modify("Jaws", [&](doc::Project& p) {
        const auto sets = testJawSets(p.workholdings.front());
        chuckId = p.workholdings.front().id;
        hardId = sets.first.id;
        p.workholdings.push_back(sets.first);
        p.workholdings.push_back(sets.second);
    });
    // The library's copy of the chuck differs from the project's: its name.
    auto package = changing->workholdingPackage(chuckId);
    if (!package) {
        std::fprintf(stderr, "the project's chuck has no package\n");
        return 2;
    }
    const std::string oldName = package->workholding.name;
    package->workholding.name += " (library)";
    const QString libraryName = QString::fromStdString(package->workholding.name);
    try {
        // The folder is the test's own (--workholding-folder): emptied first, as the sets'
        // ids differ from run to run.
        std::filesystem::remove_all(ocam::gui::WorkholdingLibrary::folder());
        std::filesystem::create_directories(ocam::gui::WorkholdingLibrary::folder());
        ocam::gui::WorkholdingLibrary::save(*package);
        // The hard set, as the project has it: put on a library chuck chosen without jaws.
        if (const auto hard = changing->workholdingPackage(hardId)) {
            ocam::gui::WorkholdingLibrary::save(*hard);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "the library copy was not written: %s\n", e.what());
        return 2;
    }
    QApplication::processEvents();
    const auto setup = [&]() -> const doc::Setup& {
        return MainWindowProbe(window).document()->project().setups.front();
    };
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
        failed += ok ? 0 : 1;
    };
    const auto rows = [](const char* what, const QStringList& list) {
        std::printf("%s:\n", what);
        for (const QString& row : list) {
            std::printf("  %s\n", row.toUtf8().constData());
        }
    };
    const auto has = [](const QStringList& list, const QString& row) {
        return list.contains(row);
    };
    // A row starting and ending so (the kind names the chuck's interface as the test chuck has it).
    const auto hasRow = [](const QStringList& list, const QString& start, const QString& end) {
        return std::any_of(list.begin(), list.end(), [&](const QString& row) {
            return row.startsWith(start) && row.endsWith(end);
        });
    };
    const QString oldQ = QString::fromStdString(oldName);
    const std::string before = MainWindowProbe(window).document()->undoLabel();

    auto* dialog = MainWindowProbe(window).setUpWorkholding(setup().id);
    if (!dialog) {
        std::fprintf(stderr, "no workholding dialog\n");
        return 3;
    }
    QApplication::processEvents();
    rows("holds the stock", WorkholdingSetupDialogProbe(*dialog).holdingRows());
    rows("jaws", WorkholdingSetupDialogProbe(*dialog).jawRows());
    rows("copies", WorkholdingSetupDialogProbe(*dialog).copyRows());
    expect(
        has(WorkholdingSetupDialogProbe(*dialog).holdingRows(), QStringLiteral("(none) |  | ")) &&
            hasRow(WorkholdingSetupDialogProbe(*dialog).holdingRows(),
                   oldQ + QStringLiteral(" | Chuck ("),
                   QStringLiteral(") | This project (the library's differs)")),
        "the chuck is the project's, the library's differs");
    // No entry for the top jaws modelled with the chuck: it holds by a jaw set, and says so.
    expect(WorkholdingSetupDialogProbe(*dialog).jawRows().size() == 3 &&
               has(WorkholdingSetupDialogProbe(*dialog).jawRows(),
                   QStringLiteral("Step jaws (test) (OD) | Hard jaws | This project")) &&
               has(WorkholdingSetupDialogProbe(*dialog).jawRows(),
                   QStringLiteral("Soft jaws (test) | Soft jaws | This project only")),
           "every way each set goes on");
    expect(WorkholdingSetupDialogProbe(*dialog).problemText() ==
               QStringLiteral("Choose the chuck's jaws in Jaw Selection."),
           "no jaws chosen yet: said");
    expect(
        has(WorkholdingSetupDialogProbe(*dialog).copyRows(),
            QStringLiteral("%1 | %2 | Differs").arg(oldQ, QString::fromStdString(setup().name))) &&
            has(WorkholdingSetupDialogProbe(*dialog).copyRows(),
                QStringLiteral("Step jaws (test) | (none) | Same")),
        "the project's copies, who uses them, the library's");
    expect(
        WorkholdingSetupDialogProbe(*dialog).chooseJaws(QStringLiteral("Step jaws (test) (OD)")) &&
            dialog->updateCopy(oldQ),
        "a jaw set chosen, the chuck updated");
    rows("copies after", WorkholdingSetupDialogProbe(*dialog).copyRows());
    expect(has(WorkholdingSetupDialogProbe(*dialog).copyRows(),
               QStringLiteral("%1 | %2 | Same")
                   .arg(libraryName, QString::fromStdString(setup().name))) &&
               has(WorkholdingSetupDialogProbe(*dialog).copyRows(),
                   QStringLiteral("Step jaws (test) | %1 | Same")
                       .arg(QString::fromStdString(setup().name))) &&
               WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(),
           "in the dialog: the library's chuck, the set used, held");
    expect(!setup().workholding->jawSet &&
               MainWindowProbe(window).document()->project().findWorkholding(chuckId)->name ==
                   oldName,
           "the project as it was while the dialog is open");
    if (!png.isEmpty()) {
        for (int i = 0; i < 50; ++i) {
            QApplication::processEvents();
            QThread::msleep(10);
        }
        WorkholdingSetupDialogProbe(*dialog).snapshot().save(png);
    }
    // A chuck that takes jaw sets, chosen from the library: the library's set that fits goes on.
    const bool rechosen =
        WorkholdingSetupDialogProbe(*dialog).chooseHolding(QStringLiteral("(none)")) &&
        WorkholdingSetupDialogProbe(*dialog).chooseHolding(libraryName);
    const auto& apart = dialog->edited().project().setups.front();
    rows("jaws for the library's chuck", WorkholdingSetupDialogProbe(*dialog).jawRows());
    expect(rechosen && apart.workholding && apart.workholding->jawSet == hardId &&
               apart.workholding->jawOption == "OD" &&
               WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(),
           "a library chuck gets the jaw set that fits");
    dialog->reject();
    QApplication::processEvents();
    expect(!setup().workholding->jawSet &&
               MainWindowProbe(window).document()->project().findWorkholding(chuckId)->name ==
                   oldName &&
               MainWindowProbe(window).document()->undoLabel() == before,
           "Cancel: nothing changed");

    const doc::Project beforeOk = MainWindowProbe(window).document()->project();
    dialog = MainWindowProbe(window).setUpWorkholding(setup().id);
    QApplication::processEvents();
    const bool chosen =
        dialog &&
        WorkholdingSetupDialogProbe(*dialog).chooseJaws(QStringLiteral("Step jaws (test) (OD)")) &&
        dialog->updateCopy(oldQ);
    if (dialog) {
        dialog->accept();
    }
    QApplication::processEvents();
    const doc::WorkholdingTemplate* chuck =
        MainWindowProbe(window).document()->project().findWorkholding(chuckId);
    expect(chosen && setup().workholding->jawSet == hardId &&
               setup().workholding->jawOption == "OD" && chuck &&
               chuck->name == package->workholding.name &&
               MainWindowProbe(window).document()->undoLabel() == "Set up workholding",
           "OK: the set and the library's chuck, one undo step");
    expect(undoesExactly(window, beforeOk), "Undo and Redo give the projects back exactly");
    const auto* named = window.findChild<QLabel*>(QStringLiteral("setupWorkholdingName"));
    const auto* jaws = window.findChild<QLabel*>(QStringLiteral("setupJawSetName"));
    expect(named && named->text() == libraryName && jaws &&
               jaws->text() == QStringLiteral("Step jaws (test) (OD)") &&
               !window.findChild<QLabel*>(QStringLiteral("setupWorkholdingNewer")),
           "the page names them, nothing differs");
    std::printf("workholding setup test: %s\n", failed == 0 ? "all ok" : "WRONG");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// A setup keeping its source's vise (DL-0101), on the vise project: a second setup takes its
/// stock from the first, and its page's "Workholding: same as source setup" keeps the first's
/// vise where its jaws closed, read-only with a note naming the first setup. The window is saved
/// to `<prefix>_table.png`. Then the second setup moves the same clamped vise onto a 4th axis's
/// faceplate (the generic 4-axis mill's, turned 90 degrees about Y, with a facing of the block's
/// front) and is saved as `<prefix>.ocam` for --screenshot-sim. The exit code of the test.
int keepWorkholdingTestRun(ocam::gui::MainWindow& window, const QString& prefix) {
    namespace doc = ocam::document;
    using ocam::Uuid;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
        failed += ok ? 0 : 1;
    };
    // The page is built again a moment after a change or a selection.
    const auto settle = [] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 1500) {
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const doc::Project& project = probe.document()->project();
    if (project.setups.size() != 1 || !project.setups.front().workholding) {
        std::fprintf(stderr, "the vise project has one setup with a vise\n");
        return 3;
    }
    const Uuid firstId = project.setups.front().id;
    const Uuid secondId = Uuid::generate();
    probe.modify("Second setup", [&](doc::Project& p) {
        doc::Setup two = *p.findSetup(firstId);
        two.id = secondId;
        two.name = "Same clamping";
        two.workholding.reset();
        two.stock = doc::Stock{};
        two.stock.kind = doc::StockKind::FromSetup;
        two.stock.sourceSetup = firstId;
        two.operations.clear();
        p.setups.push_back(two);
    });
    const auto first = [&]() -> const doc::Setup& {
        return *probe.document()->project().findSetup(firstId);
    };
    const auto second = [&]() -> const doc::Setup& {
        return *probe.document()->project().findSetup(secondId);
    };
    settle(); // the project tree shows the new setup
    probe.selectLastSetup();
    settle();
    auto* same = window.findChild<QCheckBox*>(QStringLiteral("setupSameWorkholding"));
    std::printf("the option: %s, %s, %s\n", same ? "found" : "not found",
                same && same->isEnabled() ? "enabled" : "disabled",
                same && same->isChecked() ? "on" : "off");
    expect(same && same->isEnabled() && !same->isChecked() && !second().workholding,
           "the option, off: no workholding");
    if (!same) {
        return 4;
    }
    same->click();
    settle();
    expect(second().stock.workholdingFromSource && second().workholding &&
               *second().workholding == *first().workholding,
           "on: the first setup's vise");
    const auto* note = window.findChild<QLabel*>(QStringLiteral("setupWorkholdingLinked"));
    const auto* setUp = window.findChild<QPushButton*>(QStringLiteral("setupWorkholdingNameSetUp"));
    expect(note && note->text().contains(QString::fromStdString(first().name)) && setUp &&
               setUp->isEnabled() &&
               setUp->toolTip().contains(QString::fromStdString(first().name)),
           "read-only, naming the first setup, Set up... opening it there");
    // The same bodies at the same places in the project.
    const auto bodies = [&](const doc::Setup& s) {
        std::vector<std::pair<std::string, ocam::geom3d::Aabb3>> out;
        for (ocam::sim::FixtureBody body : doc::fixtureBodiesInWcs(*probe.document(), s)) {
            body.mesh.transform(s.wcs.toParent());
            out.emplace_back(body.name, body.mesh.bounds());
        }
        return out;
    };
    const auto sameBodies = [](const auto& a, const auto& b) {
        bool equal = !a.empty() && a.size() == b.size();
        for (std::size_t k = 0; equal && k < a.size(); ++k) {
            equal = a[k].first == b[k].first && (a[k].second.min - b[k].second.min).norm() < 1e-6 &&
                    (a[k].second.max - b[k].second.max).norm() < 1e-6;
        }
        return equal;
    };
    const auto held = bodies(first());
    expect(sameBodies(bodies(second()), held), "the vise where its jaws closed in the first setup");
    if (!prefix.isEmpty()) {
        expect(grabWithView(window, *probe.view()).save(prefix + QStringLiteral("_table.png")),
               "the table screenshot is written");
    }

    // The same clamped vise onto the 4th axis: its mount on the faceplate, its up along +X.
    const Vec3 faceplate(-180, 0, 0);
    const ocam::tooling::Tool& mill = probe.document()->project().tools.tools.front();
    const Uuid millId = mill.id;
    const Uuid presetId = mill.presets.front().id;
    probe.modify("On the 4th axis", [&](doc::Project& p) {
        doc::Setup& s = *p.findSetup(secondId);
        s.machine = "generic-4axis-vmc";
        doc::SetupPlacement placement =
            doc::defaultPlacement(*ocam::machine::builtinMachine(s.machine));
        placement.target = faceplate;
        placement.workPoint.reset();
        placement.mountPoint = doc::MountPoint::WorkholdingDatum;
        placement.rotation = Vec3(0, 90, 0);
        s.placement = placement;
        doc::Operation front;
        front.name = "Front";
        front.type = "facing";
        front.toolId = millId;
        front.presetId = presetId;
        front.orientation = doc::ToolOrientation{Vec3::UnitX(), -Vec3::UnitY(), 0};
        s.operations = {front};
    });
    settle();
    try {
        const auto pose = doc::setupWorkholdingPose(*probe.document(), second());
        if (!pose) {
            throw std::runtime_error("no workholding");
        }
        const ocam::machine::WorkMount mount =
            doc::workMount(doc::withPlacedWorkholding(*probe.document(), second()),
                           *ocam::machine::builtinMachine(second().machine));
        const Vec3 up = (mount.wcs * second().wcs.toParent().inverse()).linear() * Vec3::UnitZ();
        std::printf("on the machine: carried by %s, mount (%.3f, %.3f, %.3f), up (%.3f, %.3f, "
                    "%.3f)\n",
                    mount.carrier.c_str(), (mount.wcs * pose->mount).x(),
                    (mount.wcs * pose->mount).y(), (mount.wcs * pose->mount).z(), up.x(), up.y(),
                    up.z());
        expect(pose && mount.carrier == "A" &&
                   ((mount.wcs * pose->mount) - faceplate).norm() < 1e-6 &&
                   up.isApprox(Vec3::UnitX(), 1e-9),
               "the vise on the faceplate, its up along +X");
    } catch (const std::exception& e) {
        std::printf("on the machine: %s\n", e.what());
        expect(false, "the vise on the faceplate, its up along +X");
    }
    expect(*second().workholding == *first().workholding && sameBodies(bodies(second()), held),
           "nothing moved inside the vise");
    if (!prefix.isEmpty()) {
        probe.saveAs(std::filesystem::path(prefix.toStdWString() + L".ocam"));
    }
    std::printf("keep workholding test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 9;
}

/// A WCS turned on the vise project (issue #70, DL-0103), with the setup placed on the machine by
/// its WCS origin: the setup page's WCS axes "X and Z from picks", X picked on the block's top
/// edge along Y at X 0 in the top view, then another "Origin from". The WCS turns a quarter about
/// Z and its origin moves; the vise, the stock and the work on the machine stay where they are,
/// the vise's values as they were, and the placement is now by the point where the origin was.
/// The window, in the same
/// isometric view, is saved to `<prefix>_before.png` and `<prefix>_after.png`. The exit code of
/// the test.
int wcsTurnTestRun(ocam::gui::MainWindow& window, const QString& prefix) {
    namespace doc = ocam::document;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto settle = [] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 1500) {
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    // A refused edit shows a message box: say what it says and close it, rather than wait.
    QTimer refusals;
    QObject::connect(&refusals, &QTimer::timeout, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            std::printf("message: %s\n", box->text().toUtf8().constData());
            std::fflush(stdout);
            failed += 1;
            box->close();
        }
    });
    refusals.start(200);
    const doc::Project& project = probe.document()->project();
    if (project.setups.size() != 1 || !project.setups.front().workholding) {
        std::fprintf(stderr, "the vise project has one setup with a vise\n");
        return 3;
    }
    const ocam::Uuid id = project.setups.front().id;
    const auto setup = [&]() -> const doc::Setup& {
        return *probe.document()->project().findSetup(id);
    };
    probe.modify("Place by the WCS origin", [&](doc::Project& p) {
        doc::SetupPlacement placement;
        placement.target = Vec3(100, 50, 0);
        placement.mountPoint = doc::MountPoint::WcsOrigin;
        p.findSetup(id)->placement = placement;
    });
    settle();
    // The vise's bodies and the stock, where they are in the project; the project on the machine.
    const auto bodies = [&] {
        std::vector<std::pair<std::string, ocam::geom3d::Aabb3>> out;
        for (ocam::sim::FixtureBody body : doc::fixtureBodiesInWcs(*probe.document(), setup())) {
            body.mesh.transform(setup().wcs.toParent());
            out.emplace_back(body.name, body.mesh.bounds());
        }
        return out;
    };
    const auto stock = [&] {
        const auto shape = probe.document()->stockShape(id);
        return shape ? shape->bounds() : ocam::geom3d::Aabb3{};
    };
    const auto onMachine = [&] {
        const doc::Setup placed = doc::withPlacedWorkholding(*probe.document(), setup());
        return doc::projectOnMachine(placed, *placed.placement);
    };
    const auto sameBox = [](const ocam::geom3d::Aabb3& a, const ocam::geom3d::Aabb3& b) {
        return !a.isEmpty() && (a.min - b.min).norm() < 1e-6 && (a.max - b.max).norm() < 1e-6;
    };
    ocam::gui::OcctView* view = probe.view();
    const auto shoot = [&](const QString& suffix) {
        view->snapView(V3d_XposYnegZpos, true);
        settle();
        if (!prefix.isEmpty()) {
            expect(grabWithView(window, *view).save(prefix + suffix), "the screenshot is written");
        }
    };
    const auto viseBefore = bodies();
    const ocam::geom3d::Aabb3 stockBefore = stock();
    const ocam::Transform3 machineBefore = onMachine();
    const doc::SetupWorkholding holdingBefore = *setup().workholding;
    const Vec3 originBefore = setup().wcs.origin;
    shoot(QStringLiteral("_before.png"));

    const QString xz =
        QCoreApplication::translate("ocam::gui::PropertyPanel", "X and Z from picks");
    auto* axes = window.findChild<QComboBox*>(QStringLiteral("setupWcsAxes"));
    expect(axes && axes->findText(xz) >= 0, "the setup page's WCS axes");
    if (axes) {
        axes->setCurrentIndex(axes->findText(xz));
    }
    settle();
    if (auto* b = window.findChild<QPushButton*>(QStringLiteral("setupWcsPickFirst"))) {
        b->click(); // X from
    }
    view->snapView(V3d_Zpos, false);
    const QString picked =
        OcctViewProbe(*view).pickAt(OcctViewProbe(*view).widgetPoint(Vec3(0, 30, 30)));
    emit view->selectionChanged(picked);
    std::printf("picked: %s\n", picked.toUtf8().constData());
    settle();

    // Then the origin from another box.
    const QString fixtureBox =
        QCoreApplication::translate("ocam::gui::PropertyPanel", "Fixture box");
    QComboBox* from = nullptr;
    for (QComboBox* combo : window.findChildren<QComboBox*>()) {
        if (combo->isVisible() && combo->findText(fixtureBox) >= 0) {
            from = combo;
        }
    }
    expect(from != nullptr, "the setup page's Origin from");
    if (from) {
        const QString other = QCoreApplication::translate(
            "ocam::gui::PropertyPanel",
            setup().originFrom && setup().originFrom->from == doc::OriginFrom::PartBox
                ? "Stock box"
                : "Part box");
        from->setCurrentIndex(from->findText(other));
        std::printf("origin from: %s\n", other.toUtf8().constData());
    }
    settle();

    const Vec3 x = setup().wcs.normalized().xAxis;
    const Vec3 origin = setup().wcs.origin;
    std::printf("WCS X: %.6f %.6f %.6f, origin (%.3f, %.3f, %.3f) -> (%.3f, %.3f, %.3f)\n", x.x(),
                x.y(), x.z(), originBefore.x(), originBefore.y(), originBefore.z(), origin.x(),
                origin.y(), origin.z());
    expect(std::abs(std::abs(x.y()) - 1.0) < 1e-9, "the WCS turned a quarter about Z");
    expect((origin - originBefore).norm() > 1e-6, "the WCS origin moved");
    expect(*setup().workholding == holdingBefore, "the vise's values as they were");
    const auto viseAfter = bodies();
    bool same = !viseBefore.empty() && viseAfter.size() == viseBefore.size();
    for (std::size_t k = 0; same && k < viseAfter.size(); ++k) {
        same = viseAfter[k].first == viseBefore[k].first &&
               sameBox(viseAfter[k].second, viseBefore[k].second);
    }
    expect(same, "the vise where it was");
    expect(sameBox(stock(), stockBefore), "the stock where it was");
    expect(onMachine().isApprox(machineBefore, 1e-9), "the work where it was on the machine");
    const doc::SetupPlacement& placement = *setup().placement;
    std::printf("placed by: %s\n", placement.workPointOn.c_str());
    expect(placement.mountPoint == doc::MountPoint::Picked && placement.workPoint &&
               (*placement.workPoint - originBefore).norm() < 1e-9,
           "placed by the point where the WCS origin was");
    shoot(QStringLiteral("_after.png"));
    std::printf("wcs turn test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 9;
}

/// A chuck on a 4th axis (DL-0100), on the rotary project (a 4-axis mill, its Ø40 bar along WCS
/// X): the workholding dialog puts the library's chuck on the setup, "Chuck faces" turns it to
/// face WCS +X, so it grips the bar's end on the A axis and its jaws are named along WCS Y and Z;
/// OK takes it as one undo step. Saves the dialog to `png` if given. The exit code of the test.
/// Every page of the project in the Properties dock at the window's default size (#85): each
/// setup, operation (every tab) and model page, all sections open, fits the dock with no
/// horizontal scroll bar. When the first setup has workholding, a second setup takes its stock
/// from it and ticks "Workholding: same as source setup" (a long check box text), and is
/// checked too. With `dir`, each setup page is saved there as the window (`setup_<n>.png`,
/// `same_workholding.png`). The exit code of the test.
int pageWidthTestRun(ocam::gui::MainWindow& window, const QString& dir) {
    namespace doc = ocam::document;
    MainWindowProbe probe(window);
    int failed = 0;
    // The page is built again a moment after a change or a selection.
    const auto settle = [] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 800) {
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const auto* dock = window.findChild<QDockWidget*>(QStringLiteral("propertiesDock"));
    const auto check = [&](const QString& what, const QString& shot) {
        settle();
        ocam::gui::PropertyPanel* panel = probe.propertyPanel();
        const QStringList problems = panel ? PropertyPanelProbe(*panel).widthProblems()
                                           : QStringList{QStringLiteral("none")};
        std::printf("%s: %s\n", what.toUtf8().constData(),
                    problems.isEmpty() ? "fits" : "WIDER THAN THE DOCK");
        for (const QString& p : problems) {
            std::printf("  %s\n", p.toUtf8().constData());
        }
        failed += problems.isEmpty() ? 0 : 1;
        if (!dir.isEmpty() && !shot.isEmpty()) {
            QDir().mkpath(dir);
            grabWithView(window, *probe.view()).save(QDir(dir).filePath(shot + ".png"));
        }
    };
    std::printf("window %d x %d, Properties dock %d px\n", window.width(), window.height(),
                dock ? dock->width() : -1);
    const doc::Project project = probe.document()->project(); // as opened
    for (std::size_t i = 0; i < project.setups.size(); ++i) {
        const doc::Setup& setup = project.setups[i];
        probe.selectSetup(setup.id);
        check(QStringLiteral("setup '%1'").arg(QString::fromStdString(setup.name)),
              QStringLiteral("setup_%1").arg(i + 1));
        for (const doc::Operation& op : setup.operations) {
            probe.selectOperationById(op.id);
            check(QStringLiteral("operation '%1'").arg(QString::fromStdString(op.name)), {});
        }
    }
    for (const doc::ModelEntry& model : project.models) {
        probe.selectModel(model.id);
        check(QStringLiteral("model '%1'").arg(QString::fromStdString(model.name)), {});
    }
    if (!project.setups.empty() && project.setups.front().workholding) {
        const ocam::Uuid firstId = project.setups.front().id;
        probe.modify("Second setup", [&](doc::Project& p) {
            doc::Setup two = *p.findSetup(firstId);
            two.id = ocam::Uuid::generate();
            two.name = "Same clamping";
            two.workholding.reset();
            two.stock = doc::Stock{};
            two.stock.kind = doc::StockKind::FromSetup;
            two.stock.sourceSetup = firstId;
            two.operations.clear();
            p.setups.push_back(two);
        });
        settle(); // the project tree shows the new setup
        probe.selectLastSetup();
        settle();
        auto* same = window.findChild<QCheckBox*>(QStringLiteral("setupSameWorkholding"));
        if (same && !same->isChecked()) {
            same->click(); // as the user does
        }
        const bool kept = probe.document()->project().setups.back().stock.workholdingFromSource;
        std::printf("workholding: same as source setup: %s\n", kept ? "on" : "NOT ON");
        failed += kept ? 0 : 1;
        check(QStringLiteral("setup keeping the source's workholding"),
              QStringLiteral("same_workholding"));
    }
    std::printf("page width test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 15;
}

int workholdingAxisTestRun(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    using ocam::Vec3;
    const auto setup = [&]() -> const doc::Setup& {
        return MainWindowProbe(window).document()->project().setups.front();
    };
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
        failed += ok ? 0 : 1;
    };
    auto* dialog = MainWindowProbe(window).setUpWorkholding(setup().id);
    if (!dialog) {
        std::fprintf(stderr, "no workholding dialog\n");
        return 3;
    }
    QApplication::processEvents();
    // The library's chuck: the first row of the kind Chuck (name | kind | where).
    QString chuckName;
    for (const QString& row : WorkholdingSetupDialogProbe(*dialog).holdingRows()) {
        const QStringList cells = row.split(QStringLiteral(" | "));
        if (cells.size() >= 2 && cells[1].startsWith(QStringLiteral("Chuck"))) {
            chuckName = cells[0];
            break;
        }
    }
    expect(!chuckName.isEmpty() && WorkholdingSetupDialogProbe(*dialog).chooseHolding(chuckName),
           "a chuck from the library");
    QApplication::processEvents();
    const auto edited = [&]() -> const doc::Setup& {
        return dialog->edited().project().setups.front();
    };
    auto* up = dialog->findChild<QComboBox*>(QStringLiteral("setupWorkholdingUp"));
    expect(up && up->currentData().toInt() == 4 && edited().workholding &&
               edited().workholding->up.isApprox(Vec3::UnitZ()),
           "Chuck faces: WCS +Z, on the table");
    if (!up) {
        return 4;
    }
    up->setCurrentIndex(up->findData(0)); // WCS +X
    for (int i = 0; i < 5; ++i) {
        QApplication::processEvents(); // the form is built again
    }
    expect(edited().workholding->up.isApprox(Vec3::UnitX()), "turned to face WCS +X");
    std::optional<doc::WorkholdingPose> pose;
    try {
        pose = doc::shownWorkholdingPose(dialog->edited(), edited());
    } catch (const std::exception& e) {
        std::printf("pose: %s\n", e.what());
    }
    // The chuck's front 15 mm (its grip length) along +X from the bar's end at X 0, on the A axis.
    const Vec3 front = pose ? Vec3(pose->templateToWcs.translation()) : Vec3::Zero();
    std::printf("chuck axis (%.3f, %.3f, %.3f), opening %.3f\n",
                pose ? (pose->templateToWcs.linear() * Vec3::UnitZ()).x() : 0.0,
                pose ? (pose->templateToWcs.linear() * Vec3::UnitZ()).y() : 0.0,
                pose ? (pose->templateToWcs.linear() * Vec3::UnitZ()).z() : 0.0,
                pose ? pose->opening : 0.0);
    expect(pose && (pose->templateToWcs.linear() * Vec3::UnitZ()).isApprox(Vec3::UnitX(), 1e-9) &&
               std::abs(front.y()) < 0.05 && std::abs(front.z()) < 0.05 &&
               std::abs(pose->opening - 40.0) < 0.05 && pose->warnings.empty(),
           "the chuck on the A axis grips the Ø40 bar");
    const auto* along = dialog->findChild<QComboBox*>(QStringLiteral("setupJawAlong"));
    QStringList alongItems;
    for (int i = 0; along && i < along->count(); ++i) {
        alongItems << along->itemText(i);
    }
    std::printf("first jaw along: %s\n",
                alongItems.join(QStringLiteral(", ")).toUtf8().constData());
    // Named by the stock's axes (DL-0103): what the chuck stands along.
    expect(alongItems == QStringList{QStringLiteral("Stock Y"), QStringLiteral("Stock Z"),
                                     QStringLiteral("Stock -Y"), QStringLiteral("Stock -Z")},
           "the jaws are named across the A axis");
    expect(WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(), "no problem");
    if (!png.isEmpty()) {
        waitFor(500);
        WorkholdingSetupDialogProbe(*dialog).snapshot().save(png);
    }
    dialog->accept();
    QApplication::processEvents();
    expect(setup().workholding && setup().workholding->up.isApprox(Vec3::UnitX()) &&
               MainWindowProbe(window).document()->undoLabel() == "Set up workholding",
           "OK: facing +X, one undo step");
    std::printf("workholding axis test: %s\n", failed == 0 ? "all ok" : "WRONG");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// A wrapped pocket that runs into the chuck (DL-0106), on the rotary project: the chuck put on
/// its 4th axis as --workholding-axis-test does, so its jaws cover the ring groove. The pocket's
/// toolpath is generated and kept, the operation shows as an error in the tree, its page's box
/// lists the places with links, and a link shows the simulation at its place. Saves the window
/// to `png` if given. The exit code of the test.
int fixtureHitsTestRun(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    if (workholdingAxisTestRun(window, QString()) != 0) {
        return 3;
    }
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
        failed += ok ? 0 : 1;
    };
    MainWindowProbe probe(window);
    QElapsedTimer timer;
    timer.start();
    while ((probe.toolpathsBusy() ||
            !probe.toolpath(probe.document()->project().setups.front().operations.front().id)) &&
           timer.elapsed() < 240000) {
        waitFor(50);
    }
    const doc::Operation& op = probe.document()->project().setups.front().operations.front();
    const auto path = probe.toolpath(op.id);
    expect(path && !path->moves.empty() && !path->fixtureHits.empty() && path->hasFixtureContact(),
           "the pocket generated, its contacts with the chuck kept");
    if (!path || path->fixtureHits.empty()) {
        return 4;
    }
    std::printf("fixture hits: %zu\n", path->fixtureHits.size());
    expect(probe.operationState(op.id) ==
               static_cast<int>(ocam::gui::ProjectTree::OperationState::Error),
           "an error in the project tree");
    probe.selectOperation(0);
    waitFor(300);
    auto* box = window.findChild<QLabel*>(QStringLiteral("toolpathIssues"));
    const QString text = box ? box->text() : QString();
    std::printf("issues box: %s\n", text.toUtf8().constData());
    expect(box && box->isVisible() && box->property("severity").toString() == "error" &&
               text.contains(QStringLiteral("touch")) && text.contains(QStringLiteral(" into '")) &&
               text.contains(QStringLiteral("href=\"hit:0\"")),
           "the page's box lists the places, as an error");
    if (!box) {
        return 5;
    }
    // The last place listed: the simulation shows the operation at its first move's end.
    const int index = static_cast<int>(std::min<std::size_t>(path->fixtureHits.size(), 20)) - 1;
    auto* sim = probe.simulationPanel();
    SimulationPanelProbe(*sim).setResolutionMm(1.0);
    emit box->linkActivated(QStringLiteral("hit:%1").arg(index)); // as a click on it does
    timer.restart();
    waitFor(200);
    while ((probe.simulationBusy() || !SimulationPanelProbe(*sim).hasSimulation()) &&
           timer.elapsed() < 300000) {
        waitFor(50);
    }
    waitFor(300);
    const std::size_t move =
        ocam::toolpath::expandCycles(*path).fixtureHits[static_cast<std::size_t>(index)].firstMove;
    const auto [shownOp, shownMove] = SimulationPanelProbe(*sim).position();
    std::printf("simulation at %d:%zu, the place at 0:%zu\n", shownOp, shownMove, move + 1);
    expect(shownOp == 0 && shownMove == move + 1, "the link shows the simulation at the place");
    if (!png.isEmpty()) {
        window.grab().save(png);
    }
    std::printf("fixture hits test: %s\n", failed == 0 ? "all ok" : "WRONG");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}
/// An operation's orientation is a rotation of the setup's WCS only (#90, DL-0105), on the 3+2
/// plate project: Z ⟂ face on the plate's front face turns the first operation's tool axis to it
/// and leaves its origin at the WCS origin, the Tilt shows 90°, a typed Tilt turns it, and Reset
/// orientation clears it. The tab has no origin fields. The exit code of the test.
int operationOrientationTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "WRONG");
        failed += ok ? 0 : 1;
    };
    const auto settle = [] {
        waitFor(1500);
    };
    const doc::Document& document = *probe.document();
    if (document.project().setups.empty() || document.project().setups.front().operations.empty() ||
        document.project().models.empty()) {
        std::fprintf(stderr, "operation orientation test: needs the plate project\n");
        return 2;
    }
    const doc::Setup& setup = document.project().setups.front();
    const ocam::Uuid opId = setup.operations.front().id;
    const auto op = [&]() -> const doc::Operation& {
        return *probe.document()->project().findOperation(opId);
    };
    // The face the WCS's -Y points out of, its centre away from the WCS origin.
    const doc::ModelEntry& entry = document.project().models.front();
    const ocam::cad::Model* model = document.model(entry.id);
    const ocam::Transform3 toWcs = setup.wcs.toParent().inverse() * entry.placement.toParent();
    std::optional<doc::ShapeRef> front;
    for (int i = 1; model && i <= ocam::cad::subShapeCount(*model, ocam::cad::SubShapeType::Face);
         ++i) {
        const auto plane = ocam::cad::facePlane(*model, i);
        if (plane && (toWcs.linear() * plane->normal).isApprox(-Vec3::UnitY(), 1e-9)) {
            front = doc::ShapeRef{entry.id, ocam::cad::SubShapeType::Face, i,
                                  ocam::cad::signatureOf(*model, ocam::cad::SubShapeType::Face, i)};
            break;
        }
    }
    if (!front || (toWcs * front->signature.centroid).norm() < 1.0) {
        std::fprintf(stderr, "operation orientation test: no front face off the WCS origin\n");
        return 2;
    }
    probe.selectOperation(0);
    settle();
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    if (!panel) {
        std::fprintf(stderr, "operation orientation test: no property panel\n");
        return 2;
    }
    expect(!op().orientation, QStringLiteral("starts on the setup's WCS"));

    // Z ⟂ face, then the front face picked.
    auto* zFace = panel->findChild<QPushButton*>(QStringLiteral("opZFace"));
    if (!zFace) {
        std::fprintf(stderr, "operation orientation test: no Z ⟂ face button\n");
        return 2;
    }
    zFace->click();
    settle();
    panel->setPickedShapesProvider([face = *front] { return std::vector<doc::ShapeRef>{face}; });
    panel->viewSelectionChanged(false, false); // as a click in the view does
    settle();
    expect(op().orientation && op().orientation->zAxis.isApprox(-Vec3::UnitY(), 1e-9),
           QStringLiteral("Z ⟂ face turns the tool axis to the face's normal"));
    const ocam::Transform3 frame = doc::operationFrame(op());
    expect(frame.translation().isZero(),
           QStringLiteral("the origin stays at the WCS origin: (%1, %2, %3)")
               .arg(frame.translation().x())
               .arg(frame.translation().y())
               .arg(frame.translation().z()));
    const auto turn = [&](const char* name) -> QDoubleSpinBox* {
        return panel->findChild<QDoubleSpinBox*>(QLatin1String(name));
    };
    QDoubleSpinBox* tilt = turn("opTilt");
    expect(tilt && std::abs(tilt->value() - 90.0) < 1e-6 && turn("opLean") &&
               std::abs(turn("opLean")->value()) < 1e-6 && turn("opSpin") &&
               std::abs(turn("opSpin")->value()) < 1e-6,
           QStringLiteral("the turns show Tilt 90, Lean 0, Spin 0"));

    // A typed Tilt turns it about the WCS X.
    if (tilt) {
        tilt->setValue(45.0);
        settle();
    }
    const double s = std::sqrt(0.5);
    expect(op().orientation && op().orientation->zAxis.isApprox(Vec3(0.0, -s, s), 1e-9) &&
               doc::operationFrame(op()).translation().isZero(),
           QStringLiteral("a typed Tilt of 45 turns the tool axis about X"));

    auto* reset = panel->findChild<QPushButton*>(QStringLiteral("opResetOrientation"));
    if (reset) {
        reset->click();
        settle();
    }
    expect(reset && !op().orientation, QStringLiteral("Reset orientation clears it"));
    std::printf("operation orientation test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 7;
}

/// How the view follows the setup's machine as it stands (DL-0077), on the turret project (a
/// horizontal lathe): the cube's names, the standard views, a click on the cube, the machine made a
/// vertical lathe and then none. Saves the 3D view as a horizontal and as a vertical lathe. The
/// exit code of the test.
int orientationTest(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    using ocam::Mat3;
    using ocam::Vec3;
    ocam::gui::OcctView* view = MainWindowProbe(window).view();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        if (!ok) {
            ++failed;
        }
    };
    const auto vec = [](const Vec3& v) {
        return QStringLiteral("(%1, %2, %3)")
            .arg(v.x(), 0, 'f', 3)
            .arg(v.y(), 0, 'f', 3)
            .arg(v.z(), 0, 'f', 3);
    };
    const auto along = [&](const Vec3& got, const Vec3& want, const QString& what) {
        expect((got - want.normalized()).norm() < 1e-3,
               QStringLiteral("%1 %2, wanted %3").arg(what, vec(got), vec(want.normalized())));
    };
    // The cube stands as the machine does; its triad names the machine's axes along the world's
    // right, back (away from the operator) and up.
    const auto cube = [&](const char* rightBackUp) {
        expect(OcctViewProbe(*view).cubeAxes() == QString::fromLatin1(rightBackUp),
               QStringLiteral("cube axes right, back, up: %1, wanted %2")
                   .arg(OcctViewProbe(*view).cubeAxes(), QString::fromLatin1(rightBackUp)));
    };
    const doc::Setup& setup = MainWindowProbe(window).document()->project().setups.front();
    const Mat3 wcs = setup.wcs.normalized().toParent().linear();
    waitFor(800);

    // A horizontal lathe: Y up, the operator at -X, the spindle's Z to the right.
    cube("Z X Y");
    expect(OcctViewProbe(*view).viewUp().dot(wcs * Vec3::UnitY()) > 0.7,
           QStringLiteral("opened with Y up: %1").arg(vec(OcctViewProbe(*view).viewUp())));
    if (!png.isEmpty()) {
        OcctViewProbe(*view).dumpImage(png); // the 3D view: a grab of the window leaves it black
    }
    const ocam::gui::Command* top = window.commands().find(QStringLiteral("view.top"));
    if (!top) {
        std::fprintf(stderr, "no Top view command\n");
        return 2;
    }
    top->action->trigger(); // View > Standard Views > Top, as Alt+1 does
    waitFor(800);
    along(OcctViewProbe(*view).viewDirection(), wcs * -Vec3::UnitY(),
          QStringLiteral("Top looks down"));
    along(OcctViewProbe(*view).viewUp(), wcs * Vec3::UnitX(),
          QStringLiteral("Top has the turret up"));
    view->snapView(V3d_Yneg, false);
    along(OcctViewProbe(*view).viewDirection(), wcs * Vec3::UnitX(),
          QStringLiteral("Front looks from the door"));
    along(OcctViewProbe(*view).viewUp(), wcs * Vec3::UnitY(), QStringLiteral("Front has Y up"));

    // A click on the cube's edge above its front face: the view from the front and above.
    view->update();
    waitFor(300);
    const QPoint edge(90, view->height() - 90 - 30);
    const QPointF global = view->mapToGlobal(QPointF(edge));
    QMouseEvent move(QEvent::MouseMove, QPointF(edge), global, Qt::NoButton, Qt::NoButton,
                     Qt::NoModifier);
    QApplication::sendEvent(view, &move);
    waitFor(200);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(edge), global, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(edge), global, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(view, &release);
    waitFor(1000);
    along(OcctViewProbe(*view).viewDirection(), wcs * Vec3(1.0, -1.0, 0.0),
          QStringLiteral("the cube's front top edge"));

    // The same machine as a vertical lathe: Z up. The view turns to it.
    auto* changing = const_cast<doc::Document*>(MainWindowProbe(window).document());
    ::ocam::test::edit(*changing).modify("Stand it up", [&](doc::Project& p) {
        ocam::machine::Machine vtl = *ocam::machine::builtinMachine(p.setups.front().machine);
        vtl.orientation = ocam::machine::MachineOrientation{ocam::machine::AxisSense::PlusZ,
                                                            ocam::machine::AxisSense::MinusX};
        p.machines.push_back(vtl);
    });
    waitFor(1000);
    cube("-Y X Z");
    expect(OcctViewProbe(*view).viewUp().dot(wcs * Vec3::UnitZ()) > 0.7,
           QStringLiteral("turned to Z up: %1").arg(vec(OcctViewProbe(*view).viewUp())));
    if (!png.isEmpty()) {
        QString vertical = png;
        vertical.insert(vertical.lastIndexOf(QLatin1Char('.')), QStringLiteral("_vertical"));
        OcctViewProbe(*view).dumpImage(vertical);
    }
    view->snapView(V3d_Yneg, false);
    along(OcctViewProbe(*view).viewDirection(), wcs * Vec3::UnitX(),
          QStringLiteral("a vertical lathe's Front from the door"));
    along(OcctViewProbe(*view).viewUp(), wcs * Vec3::UnitZ(),
          QStringLiteral("a vertical lathe's Front, Z up"));

    // No machine of its own: the generic mill, as before.
    ::ocam::test::edit(*changing).modify("No machine", [&](doc::Project& p) {
        p.machines.clear();
        p.setups.front().machine.clear();
    });
    waitFor(1000);
    cube("X Y Z");
    view->snapView(V3d_Zpos, false);
    along(OcctViewProbe(*view).viewDirection(), wcs * -Vec3::UnitZ(),
          QStringLiteral("a mill's Top looks down Z"));
    along(OcctViewProbe(*view).viewUp(), wcs * Vec3::UnitY(),
          QStringLiteral("a mill's Top has Y up"));
    return failed == 0 ? 0 : 6;
}

template <typename T> T* namedChild(QWidget& root, const QString& name);

/// The Front and Back limits of a rotary operation (DL-0108) on its Heights tab, on the rotary
/// project: each row's reference, offset, end and Pick change the operation as shown; the rings
/// show in the view while the tab is open and go with it. The exit code of the test.
int limitsTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto settle = [] {
        waitFor(300);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        waitFor(100);
    };
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    std::vector<ocam::view::LimitRing> rings;
    bool ringsSent = false;
    // The receiver lives as long as `rings`: the panel sends its rings again when the window
    // closes at exit, after this function has returned.
    QObject listener;
    if (panel) {
        QObject::connect(panel, &ocam::gui::PropertyPanel::limitRingsShown, &listener,
                         [&](const std::vector<ocam::view::LimitRing>& shown) {
                             rings = shown;
                             ringsSent = true;
                         });
    }
    const doc::Operation& op = probe.document()->project().setups.front().operations.front();
    if (!panel || op.type != "rotary_pocket") {
        std::fprintf(stderr, "the rotary project's first operation is a wrapped pocket\n");
        return 2;
    }
    probe.selectOperation(0);
    settle();
    expect(showOperationTab(window, QStringLiteral("heights")), QStringLiteral("a Heights tab"));
    settle();
    for (const char* key : {"front", "back"}) {
        const QString k = QString::fromLatin1(key);
        expect(
            namedChild<QComboBox>(window, QStringLiteral("limitFrom_") + k) &&
                namedChild<ocam::gui::LengthSpinBox>(window, QStringLiteral("limitOffset_") + k) &&
                namedChild<QComboBox>(window, QStringLiteral("limitEnd_") + k) &&
                namedChild<QToolButton>(window, QStringLiteral("limitPick_") + k),
            QStringLiteral("the %1 limit's row").arg(k));
    }
    expect(ringsSent && rings.size() == 2, QStringLiteral("two rings while the tab is open"));

    // The Back from WCS zero, 30 in, stopping at the tool's edge.
    if (auto* from = namedChild<QComboBox>(window, QStringLiteral("limitFrom_back"))) {
        from->setCurrentIndex(from->findData(static_cast<int>(doc::LimitRef::Origin)));
    }
    settle();
    if (auto* offset =
            namedChild<ocam::gui::LengthSpinBox>(window, QStringLiteral("limitOffset_back"))) {
        offset->setMm(30.0);
    }
    settle();
    if (auto* end = namedChild<QComboBox>(window, QStringLiteral("limitEnd_back"))) {
        end->setCurrentIndex(end->findData(static_cast<int>(doc::LimitEnd::Stop)));
    }
    settle();
    const doc::LimitSetting back =
        probe.document()->project().setups.front().operations.front().limits.back;
    expect(back.from == doc::LimitRef::Origin && std::abs(back.offset - 30.0) < 1e-9 &&
               back.end == doc::LimitEnd::Stop,
           QStringLiteral("the Back is 30 from WCS zero, a stop"));
    const auto* summary = namedChild<QLabel>(window, QStringLiteral("limitsSummary"));
    expect(summary && summary->text().contains(QStringLiteral("Back at X30")),
           QStringLiteral("the page says where the Back is: ") +
               (summary ? summary->text() : QString()));
    const auto backRing = std::find_if(
        rings.begin(), rings.end(), [](const auto& r) { return r.label.rfind("Back ", 0) == 0; });
    expect(backRing != rings.end() && std::abs(backRing->centre.x() - 30.0) < 1e-6 &&
               backRing->stop,
           QStringLiteral("the Back's ring moves to X30, drawn as a stop"));

    // The Front from a picked face: the ring groove's floor, selected in the view (the shaft is
    // 40 across, the groove 2 deep: tests/fixtures/gen/FixtureSpecs.hpp).
    constexpr double kRingFloor = 18.0;
    const doc::Setup& setup = probe.document()->project().setups.front();
    const ocam::cad::Model& model = *probe.document()->model(*setup.modelId);
    int ringFloor = 0;
    for (int i = 1; i <= ocam::cad::subShapeCount(model, ocam::cad::SubShapeType::Face); ++i) {
        const auto g = ocam::cad::subShapeGeometry(model, ocam::cad::SubShapeType::Face, i);
        if (g.kind == ocam::cad::SubShapeGeometry::Kind::Cylinder &&
            std::abs(g.radius - kRingFloor) < 1e-6) {
            ringFloor = i;
            break;
        }
    }
    expect(ringFloor > 0, QStringLiteral("the ring groove's floor"));
    if (auto* pick = namedChild<QToolButton>(window, QStringLiteral("limitPick_front"))) {
        pick->click();
    }
    settle();
    probe.view()->selectShapes({{*setup.modelId, ocam::cad::SubShapeType::Face, ringFloor}});
    emit probe.view()->selectionChanged(QString()); // as a click in the view does
    settle();
    const doc::LimitSetting front =
        probe.document()->project().setups.front().operations.front().limits.front;
    expect(front.from == doc::LimitRef::Picked && front.shape && front.shape->index == ringFloor,
           QStringLiteral("Pick takes the face clicked next for the Front"));
    // The Front is now behind the Back: the page says so, and draws no rings.
    const auto* problem = namedChild<QLabel>(window, QStringLiteral("limitsSummary"));
    expect(problem && problem->text().contains(QStringLiteral("not in front of the Back")),
           QStringLiteral("a Front behind the Back is refused on the page"));
    expect(rings.empty(), QStringLiteral("no rings while the limits are refused"));

    // The Back at WCS zero again: the Front's ring at the face's centre.
    if (auto* offset =
            namedChild<ocam::gui::LengthSpinBox>(window, QStringLiteral("limitOffset_back"))) {
        offset->setMm(0.0);
    }
    settle();
    const auto frontRing = std::find_if(
        rings.begin(), rings.end(), [](const auto& r) { return r.label.rfind("Front ", 0) == 0; });
    const double ringMiddle = 12.0; // the groove from X 8 to 16
    expect(frontRing != rings.end() && std::abs(frontRing->centre.x() - ringMiddle) < 1e-3,
           QStringLiteral("the Front's ring at the face's centre"));

    // Another tab: no rings.
    showOperationTab(window, QStringLiteral("settings"));
    settle();
    expect(rings.empty(), QStringLiteral("no rings on another tab"));
    std::printf("limits test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// Organizing the program in the project tree (#140), on the rotary project with three more
/// operations and a second setup: Ctrl-clicks select several operations (and a setup alone);
/// several operations dragged onto the other setup move there in their order as one undo step;
/// a setup dragged above another reorders the setups; a toolpath cannot go among the setups nor a
/// setup into an operation; Copy and Paste put copies after the selected toolpath and at the end
/// of a setup, one undo step each; Delete takes several at once. The exit code of the test.
int treeOrganizeTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using ocam::Uuid;
    using ocam::gui::Selection;
    MainWindowProbe probe(window);
    ocam::gui::ProjectTree* tree = probe.tree();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const doc::Project* project = &probe.document()->project();
    if (project->setups.size() != 1 || project->setups.front().operations.empty()) {
        std::fprintf(stderr, "the rotary project has one setup with an operation\n");
        return 2;
    }
    const Uuid firstId = project->setups.front().id;
    const Uuid secondId = Uuid::generate();
    std::map<std::string, Uuid> ids{{"X", project->setups.front().operations.front().id}};
    probe.modify("More to organize", [&](doc::Project& p) {
        doc::Setup& first = *p.findSetup(firstId);
        first.operations.front().name = "X";
        for (const char* name : {"P1", "P2", "P3"}) {
            doc::Operation op = first.operations.front();
            op.id = Uuid::generate();
            op.name = name;
            ids[name] = op.id;
            first.operations.push_back(op);
        }
        doc::Setup second = first;
        second.id = secondId;
        second.name = "Second";
        second.operations.clear();
        second.postOptions = ocam::Json::object();
        p.setups.push_back(second);
    });
    waitFor(800);
    const auto names = [&](const Uuid& setupId) {
        QStringList out;
        if (const doc::Setup* s = probe.document()->project().findSetup(setupId)) {
            for (const auto& op : s->operations) {
                out << QString::fromStdString(op.name);
            }
        }
        return out.join(QLatin1Char(' '));
    };
    const auto trigger = [&](const char* command) {
        if (const ocam::gui::Command* c = window.commands().find(QString::fromLatin1(command))) {
            c->action->trigger();
        }
        waitFor(300);
    };
    const auto undoLabel = [&] {
        return QString::fromStdString(probe.document()->undoLabel());
    };
    ProjectTreeProbe t(*tree);
    const int op = static_cast<int>(Selection::Kind::Operation);
    const int setup = static_cast<int>(Selection::Kind::Setup);
    const auto click = [&](int kind, const Uuid& id, Qt::KeyboardModifiers keys) {
        if (const auto point = t.itemPoint(kind, id)) {
            t.click(*point, keys);
        }
        waitFor(200);
    };

    // Ctrl-clicks select several toolpaths; the panel sums them up. A setup is selected alone.
    click(op, ids["P1"], Qt::NoModifier);
    click(op, ids["P3"], Qt::ControlModifier);
    expect(tree->selection().all() == std::vector<Uuid>{ids["P1"], ids["P3"]},
           QStringLiteral("Ctrl-click selects two toolpaths"));
    click(setup, secondId, Qt::ControlModifier);
    expect(tree->selection() == Selection(Selection::Kind::Setup, secondId),
           QStringLiteral("a Ctrl-clicked setup is selected alone"));

    // Two toolpaths dragged onto the second setup: moved there in their order, one undo step.
    click(op, ids["P1"], Qt::NoModifier);
    click(op, ids["P3"], Qt::ControlModifier);
    const auto first = t.itemPoint(setup, firstId);
    expect(first && !t.dropAt(*first, 0),
           QStringLiteral("toolpaths are not dropped among the setups"));
    const auto second = t.itemPoint(setup, secondId);
    expect(second && t.dropAt(*second, 2), QStringLiteral("toolpaths drop onto a setup"));
    waitFor(500);
    expect(names(firstId) == QStringLiteral("X P2") && names(secondId) == QStringLiteral("P1 P3"),
           QStringLiteral("moved together in order: %1 | %2").arg(names(firstId), names(secondId)));
    expect(undoLabel() == QStringLiteral("Move 2 operations"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    expect(tree->selection().all() == std::vector<Uuid>{ids["P1"], ids["P3"]},
           QStringLiteral("still selected after the move"));
    // Back above X, in front of it.
    if (const auto x = t.itemPoint(op, ids["X"])) {
        expect(t.dropAt(*x, 0), QStringLiteral("toolpaths drop above a toolpath"));
    }
    waitFor(500);
    expect(names(firstId) == QStringLiteral("P1 P3 X P2") && names(secondId).isEmpty(),
           QStringLiteral("moved back in front of X: %1").arg(names(firstId)));
    trigger("edit.undo");
    trigger("edit.undo");
    expect(names(firstId) == QStringLiteral("X P1 P2 P3"),
           QStringLiteral("two undos put them back: %1").arg(names(firstId)));

    // A setup dragged above the first: the setups' order changes, one undo step.
    click(setup, secondId, Qt::NoModifier);
    if (const auto x = t.itemPoint(op, ids["X"])) {
        expect(!t.dropAt(*x, 0), QStringLiteral("a setup is not dropped among toolpaths"));
    }
    if (const auto above = t.itemPoint(setup, firstId)) {
        expect(!t.dropAt(*above, 2), QStringLiteral("a setup is not dropped into a setup"));
        expect(t.dropAt(*above, 0), QStringLiteral("a setup drops above a setup"));
    }
    waitFor(500);
    project = &probe.document()->project();
    expect(project->setups.size() == 2 && project->setups.front().id == secondId,
           QStringLiteral("the second setup is first"));
    trigger("edit.undo");
    project = &probe.document()->project();
    expect(project->setups.front().id == firstId, QStringLiteral("undone"));

    // Copy and Paste: after the selected toolpath, and at the end of a selected setup.
    click(op, ids["P1"], Qt::NoModifier);
    click(op, ids["P2"], Qt::ControlModifier);
    trigger("edit.copy");
    click(op, ids["X"], Qt::NoModifier);
    trigger("edit.paste");
    expect(names(firstId) == QStringLiteral("X P1 (copy) P2 (copy) P1 P2 P3"),
           QStringLiteral("pasted after X: %1").arg(names(firstId)));
    expect(undoLabel() == QStringLiteral("Paste operations"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    expect(tree->selection().all().size() == 2, QStringLiteral("the copies selected"));
    click(setup, secondId, Qt::NoModifier);
    trigger("edit.paste");
    expect(names(secondId) == QStringLiteral("P1 (copy 2) P2 (copy 2)"),
           QStringLiteral("pasted into the second setup: %1").arg(names(secondId)));
    // Same part, same WCS: nothing for the user to check, they stay on.
    bool on = true;
    for (const auto& o : probe.document()->project().findSetup(secondId)->operations) {
        on = on && o.enabled;
    }
    expect(on, QStringLiteral("pasted into a setup like the first, they stay on"));
    // Delete takes the selected ones at once.
    trigger("edit.delete");
    expect(names(secondId).isEmpty(), QStringLiteral("Delete removes both"));
    expect(undoLabel() == QStringLiteral("Delete 2 operations"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    // Folders (#194). New Folder from the setup's menu: an empty folder at its end.
    const int folderKind = static_cast<int>(Selection::Kind::Folder);
    const auto menuAction = [&](const char* name) -> QAction* {
        auto* menu = new QMenu(&window);
        if (!probe.contextMenu(*menu, tree->selection())) {
            return nullptr;
        }
        return menu->findChild<QAction*>(QString::fromLatin1(name));
    };
    const auto firstSetup = [&]() -> const doc::Setup& {
        return *probe.document()->project().findSetup(firstId);
    };
    click(setup, firstId, Qt::NoModifier);
    if (QAction* action = menuAction("newFolder")) {
        action->trigger();
    }
    waitFor(300);
    expect(tree->selection().kind == Selection::Kind::Folder && firstSetup().folders.size() == 1,
           QStringLiteral("New Folder makes a folder and selects it"));
    const Uuid folderId = firstSetup().folders.empty() ? Uuid() : firstSetup().folders.front().id;
    expect(undoLabel() == QStringLiteral("New folder"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    // P2 and P3 dragged onto it: they go into it, in their order, one undo step.
    click(op, ids["P2"], Qt::NoModifier);
    click(op, ids["P3"], Qt::ControlModifier);
    if (const auto f = t.itemPoint(folderKind, folderId)) {
        expect(t.dropAt(*f, 2), QStringLiteral("toolpaths drop onto a folder"));
    }
    waitFor(500);
    expect(doc::folderOperations(firstSetup(), folderId) == std::vector<Uuid>{ids["P2"], ids["P3"]},
           QStringLiteral("dragged into the folder: %1").arg(names(firstId)));
    expect(names(firstId) == QStringLiteral("X P1 (copy) P2 (copy) P1 P2 P3"),
           QStringLiteral("the order is the tree's: %1").arg(names(firstId)));
    expect(undoLabel() == QStringLiteral("Move 2 operations"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    // The folder dragged above X: it goes first with its toolpaths.
    click(folderKind, folderId, Qt::NoModifier);
    if (const auto x = t.itemPoint(op, ids["X"])) {
        expect(t.dropAt(*x, 0), QStringLiteral("a folder drops above a toolpath"));
    }
    waitFor(500);
    expect(names(firstId) == QStringLiteral("P2 P3 X P1 (copy) P2 (copy) P1"),
           QStringLiteral("the folder is first: %1").arg(names(firstId)));
    expect(undoLabel() == QStringLiteral("Move folder"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    expect(tree->selection() == Selection(Selection::Kind::Folder, folderId),
           QStringLiteral("the folder still selected"));
    // Post from its menu: the program has exactly its toolpaths.
    QString program;
    auto* answer = new QTimer(&window);
    QObject::connect(answer, &QTimer::timeout, &window, [&] {
        QWidget* modal = QApplication::activeModalWidget();
        if (auto* settings = qobject_cast<ocam::gui::PostProcessDialog*>(modal)) {
            settings->accept();
        } else if (auto* posted = qobject_cast<ocam::gui::PostDialog*>(modal)) {
            if (const auto* text = posted->findChild<QPlainTextEdit*>()) {
                program = text->toPlainText();
            }
            posted->close();
        } else if (auto* box = qobject_cast<QMessageBox*>(modal)) {
            program = QStringLiteral("message: ") + box->text();
            box->close();
        }
    });
    answer->start(100);
    QAction* post = menuAction("folderPost");
    expect(post && post->isEnabled(), QStringLiteral("the folder's menu has Post"));
    if (post) {
        post->trigger();
    }
    QElapsedTimer posting;
    posting.start();
    while (program.isEmpty() && posting.elapsed() < 120000) {
        waitFor(100);
    }
    answer->stop();
    const auto has = [&](const char* name) {
        return program.contains(QStringLiteral("(%1)").arg(QString::fromLatin1(name)),
                                Qt::CaseInsensitive);
    };
    expect(has("P2") && has("P3") && !has("X") && !has("P1") &&
               !program.contains(QStringLiteral("(copy"), Qt::CaseInsensitive),
           QStringLiteral("the folder's program has exactly its toolpaths: %1")
               .arg(program.left(300)));
    std::printf("tree organize test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// Pattern folders (#220, DL-0121), on the sample project: New Pattern Folder from the setup's
/// menu makes one (one undo step) that the tree shows with its pattern; Pocket dragged into it;
/// its page sets a 3 × 2 grid 100 mm apart with instance 4 skipped, each change one undo step;
/// Pocket's time in the tree counts its 5 instances, and the view, saved as `png`, shows the
/// copies. The exit code of the test.
int patternFolderTest(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    using ocam::Uuid;
    using ocam::gui::Selection;
    MainWindowProbe probe(window);
    ocam::gui::ProjectTree* tree = probe.tree();
    ocam::gui::PropertyPanel* panel = probe.propertyPanel();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const doc::Project& project = probe.document()->project();
    if (project.setups.empty()) {
        std::fprintf(stderr, "the sample project has a setup\n");
        return 2;
    }
    const Uuid setupId = project.setups.front().id;
    std::optional<Uuid> pocketId;
    for (const doc::Operation& op : project.setups.front().operations) {
        if (op.name == "Pocket") {
            pocketId = op.id;
        }
    }
    if (!pocketId) {
        std::fprintf(stderr, "the sample project has a Pocket\n");
        return 2;
    }
    const auto setup = [&]() -> const doc::Setup& {
        return *project.findSetup(setupId);
    };
    const auto undoLabel = [&] {
        return QString::fromStdString(probe.document()->undoLabel());
    };
    ProjectTreeProbe t(*tree);
    const int folderKind = static_cast<int>(Selection::Kind::Folder);
    const auto click = [&](int kind, const Uuid& id) {
        if (const auto point = t.itemPoint(kind, id)) {
            t.click(*point);
        }
        waitFor(200);
    };
    const auto menuAction = [&](const char* name) -> QAction* {
        auto* menu = new QMenu(&window);
        if (!probe.contextMenu(*menu, tree->selection())) {
            return nullptr;
        }
        return menu->findChild<QAction*>(QString::fromLatin1(name));
    };
    const auto treeItem = [&](const Uuid& id) -> QTreeWidgetItem* {
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->data(0, Qt::UserRole + 1).toString() ==
                QString::fromStdString(id.toString())) {
                return *it;
            }
        }
        return nullptr;
    };

    // New Pattern Folder from the setup's menu.
    click(static_cast<int>(Selection::Kind::Setup), setupId);
    QAction* add = menuAction("newPatternFolder");
    expect(add != nullptr, QStringLiteral("the setup's menu has New Pattern Folder"));
    if (add) {
        add->trigger();
    }
    waitFor(300);
    const doc::OperationFolder* folder =
        setup().folders.empty() ? nullptr : &setup().folders.front();
    expect(folder && folder->pattern && folder->pattern->kind == doc::PatternKind::Linear,
           QStringLiteral("a linear pattern folder is made"));
    if (!folder) {
        return 6;
    }
    const Uuid folderId = folder->id;
    expect(tree->selection() == Selection(Selection::Kind::Folder, folderId),
           QStringLiteral("and selected"));
    expect(undoLabel() == QStringLiteral("New pattern folder"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));

    // Pocket dragged onto it.
    click(static_cast<int>(Selection::Kind::Operation), *pocketId);
    if (const auto f = t.itemPoint(folderKind, folderId)) {
        expect(t.dropAt(*f, 2), QStringLiteral("Pocket drops onto the pattern folder"));
    }
    waitFor(500);
    expect(doc::folderOperations(setup(), folderId) == std::vector<Uuid>{*pocketId},
           QStringLiteral("Pocket is in the pattern folder"));

    // Its page: count 3, 100 mm apart, a second direction, instance 4 skipped.
    click(folderKind, folderId);
    const auto pattern = [&]() -> doc::OperationPattern {
        const doc::OperationFolder* f = doc::findFolder(setup(), folderId);
        return f && f->pattern ? *f->pattern : doc::OperationPattern{};
    };
    if (auto* count = panel->findChild<QDoubleSpinBox*>(QStringLiteral("pattern1Count"))) {
        count->setValue(3);
    }
    waitFor(300);
    expect(pattern().first.count == 3, QStringLiteral("Count sets direction 1's count"));
    expect(undoLabel() == QStringLiteral("Change pattern"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    if (auto* spacing =
            panel->findChild<ocam::gui::LengthSpinBox*>(QStringLiteral("pattern1Spacing"))) {
        spacing->setMm(100.0);
    }
    waitFor(300);
    expect(std::abs(pattern().first.spacing - 100.0) < 1e-9,
           QStringLiteral("Spacing sets direction 1's spacing: %1").arg(pattern().first.spacing));
    if (auto* grid = panel->findChild<QCheckBox*>(QStringLiteral("patternGrid"))) {
        grid->setChecked(true);
    }
    waitFor(300);
    if (auto* spacing =
            panel->findChild<ocam::gui::LengthSpinBox*>(QStringLiteral("pattern2Spacing"))) {
        spacing->setMm(100.0);
    }
    waitFor(300);
    expect(pattern().second && pattern().second->count == 2 &&
               std::abs(pattern().second->spacing - 100.0) < 1e-9,
           QStringLiteral("a second direction, 2 instances 100 mm apart"));
    if (auto* skip = panel->findChild<QLineEdit*>(QStringLiteral("patternSkip"))) {
        skip->setText(QStringLiteral("4"));
        emit skip->editingFinished();
    }
    waitFor(300);
    expect(pattern().skip == std::vector<int>{4}, QStringLiteral("Skip takes instance 4"));
    const QString summary = QString::fromStdString(
        doc::patternSummary(pattern(), probe.document()->project().displayUnit));
    QTreeWidgetItem* folderItem = treeItem(folderId);
    expect(folderItem && folderItem->text(1) == summary,
           QStringLiteral("the tree shows the pattern: %1 | %2")
               .arg(folderItem ? folderItem->text(1) : QString(), summary));
    // A skip it does not have is refused: the pattern stays.
    QTimer::singleShot(400, &window, [] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            box->close();
        }
    });
    if (auto* skip = panel->findChild<QLineEdit*>(QStringLiteral("patternSkip"))) {
        skip->setText(QStringLiteral("9"));
        emit skip->editingFinished();
    }
    waitFor(800);
    expect(pattern().skip == std::vector<int>{4}, QStringLiteral("instance 9 is refused"));

    // Pocket generated again: its time counts its 5 instances, the view shows the copies.
    QElapsedTimer timer;
    timer.start();
    do {
        waitFor(200);
    } while ((probe.toolpathsBusy() || !probe.toolpath(*pocketId)) && timer.elapsed() < 240000);
    QTreeWidgetItem* pocketItem = treeItem(*pocketId);
    const QString tip = pocketItem ? pocketItem->toolTip(0) : QString();
    expect(tip.contains(QStringLiteral(" × 5 = ")),
           QStringLiteral("Pocket's time counts its 5 instances: %1").arg(tip.left(300)));
    click(folderKind, folderId);
    // From the top, everything in sight: Pocket at its five instances.
    if (const ocam::gui::Command* top = window.commands().find(QStringLiteral("view.top"))) {
        top->action->trigger();
    }
    probe.view()->fitAll();
    waitFor(500);
    if (!png.isEmpty()) {
        expect(OcctViewProbe(*probe.view()).dumpImage(png), QStringLiteral("the view saved"));
    }
    // Make Plain Folder from its menu: the pattern goes, one undo step.
    if (QAction* plain = menuAction("folderPattern")) {
        plain->trigger();
    }
    waitFor(300);
    const doc::OperationFolder* plainFolder = doc::findFolder(setup(), folderId);
    expect(plainFolder && !plainFolder->pattern,
           QStringLiteral("Make Plain Folder takes the pattern away"));
    expect(undoLabel() == QStringLiteral("Make plain folder"),
           QStringLiteral("one undo step: %1").arg(undoLabel()));
    std::printf("pattern folder test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// A double-click on a setup in the project tree (#79), on the rotary project (a 4-axis mill) with
/// three setups added: a 3-axis one, one with a turned WCS and one on a horizontal lathe. Each
/// double-click, on a setup current or not, makes it current and shows what Alt+7 then shows: the
/// same camera direction, up and fit, and "Isometric view" in the status bar. A double-click
/// leaves the setup expanded as it was, and a single click only selects. The exit code of the
/// test.
int setupDoubleClickTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using ocam::Uuid;
    using ocam::Vec3;
    using ocam::gui::Selection;
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    ocam::gui::ProjectTree* tree = probe.tree();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto vec = [](const Vec3& v) {
        return QStringLiteral("(%1, %2, %3)")
            .arg(v.x(), 0, 'f', 3)
            .arg(v.y(), 0, 'f', 3)
            .arg(v.z(), 0, 'f', 3);
    };
    const ocam::gui::Command* isometric = window.commands().find(QStringLiteral("view.isometric"));
    const doc::Project& project = probe.document()->project();
    if (!isometric || project.setups.size() != 1 || project.setups.front().operations.empty()) {
        std::fprintf(stderr, "the rotary project has one setup with an operation\n");
        return 2;
    }
    const Uuid rotaryId = project.setups.front().id;
    const Uuid millId = Uuid::generate();
    const Uuid turnedId = Uuid::generate();
    const Uuid latheId = Uuid::generate();
    probe.modify("More setups", [&](doc::Project& p) {
        const auto add = [&](const Uuid& id, const char* name, const char* machine,
                             const doc::Frame& wcs) {
            doc::Setup s = *p.findSetup(rotaryId);
            s.id = id;
            s.name = name;
            s.machine = machine;
            s.wcs = wcs;
            s.operations.clear();
            p.setups.push_back(s);
        };
        add(millId, "3-axis", "", doc::Frame{});
        // Seen from the front: Z towards the operator (-Y), X along X.
        add(turnedId, "Turned WCS", "", doc::Frame{Vec3::Zero(), Vec3::UnitX(), -Vec3::UnitY()});
        add(latheId, "Lathe", "generic-2axis-lathe", doc::Frame{});
    });
    waitFor(1000); // the tree shows them
    const auto current = [&] {
        return tree->selection();
    };
    const auto status = [&] {
        return window.statusBar()->currentMessage();
    };
    // Where a fixed point of the project shows: the same fit puts it at the same place.
    const Vec3 mark(10.0, 20.0, 5.0);
    struct Camera {
        Vec3 direction;
        Vec3 up;
        QPoint mark;
    };
    const auto camera = [&] {
        OcctViewProbe v(*view);
        return Camera{v.viewDirection(), v.viewUp(), v.widgetPoint(mark)};
    };
    const auto sameCamera = [&](const Camera& got, const Camera& want, const QString& what) {
        expect((got.direction - want.direction).norm() < 1e-3 && (got.up - want.up).norm() < 1e-3 &&
                   (got.mark - want.mark).manhattanLength() <= 2,
               QStringLiteral("%1: direction %2 up %3 at (%4, %5); Alt+7: %6 %7 at (%8, %9)")
                   .arg(what, vec(got.direction), vec(got.up))
                   .arg(got.mark.x())
                   .arg(got.mark.y())
                   .arg(vec(want.direction), vec(want.up))
                   .arg(want.mark.x())
                   .arg(want.mark.y()));
    };
    // Double-clicks a setup's line from the bottom view and compares the camera with Alt+7's.
    const auto doubleClick = [&](const Uuid& id, const QString& name) {
        const auto point = ProjectTreeProbe(*tree).setupPoint(id);
        if (!point) {
            expect(false, name + QStringLiteral(": its line in the tree"));
            return;
        }
        const bool wasCurrent = current() == Selection{Selection::Kind::Setup, id};
        const bool expanded = ProjectTreeProbe(*tree).setupExpanded(id);
        view->snapView(V3d_Zneg, false);
        window.statusBar()->clearMessage();
        ProjectTreeProbe(*tree).doubleClick(*point);
        waitFor(1000);
        const Camera got = camera();
        expect(current() == Selection{Selection::Kind::Setup, id},
               name + (wasCurrent ? QStringLiteral(" (current): current")
                                  : QStringLiteral(" (not current): made current")));
        expect(ProjectTreeProbe(*tree).setupExpanded(id) == expanded,
               name + QStringLiteral(": not expanded or collapsed"));
        view->snapView(V3d_Zneg, false);
        isometric->action->trigger(); // Alt+7
        waitFor(1000);
        sameCamera(got, camera(), name);
    };
    waitFor(800);
    expect(current() == Selection{Selection::Kind::Setup, rotaryId}, "the 4th axis setup current");
    doubleClick(millId, QStringLiteral("3-axis"));

    // A single click only selects: the view stays as it is.
    view->snapView(V3d_Zneg, false);
    window.statusBar()->clearMessage();
    const Camera before = camera();
    if (const auto point = ProjectTreeProbe(*tree).setupPoint(turnedId)) {
        ProjectTreeProbe(*tree).click(*point);
    }
    waitFor(1000);
    const Camera after = camera();
    expect(current() == Selection{Selection::Kind::Setup, turnedId} &&
               (after.direction - before.direction).norm() < 1e-6 && status().isEmpty(),
           QStringLiteral("a single click selects, the view stays: direction %1")
               .arg(vec(after.direction)));

    doubleClick(turnedId, QStringLiteral("Turned WCS"));
    doubleClick(latheId, QStringLiteral("Lathe"));
    doubleClick(rotaryId, QStringLiteral("4th axis"));
    std::printf("setup double-click test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// Tools listed by number, then name, as on a machine's tool table (#86), on the sample project:
/// its own tools are renumbered from 10, then a tap numbered 2 is added before a drill numbered 1.
/// The project tree's Tools group and the project tools window list T1 first and the rest by
/// number; the project keeps the order the tools were added in. In the window, a click on the T
/// header lists them the other way round and a second click puts them back, and a new number
/// moves its tool in the list with it still selected. The exit code of the test.
int toolOrderTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    namespace tooling = ocam::tooling;
    using ocam::gui::ToolLibraryDialog;
    MainWindowProbe probe(window);
    ocam::gui::ProjectTree* tree = probe.tree();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto same = [&](const QStringList& got, const QStringList& want, const QString& what) {
        expect(got == want,
               QStringLiteral("%1: [%2]%3")
                   .arg(what, got.join(QStringLiteral(" | ")),
                        got == want
                            ? QString()
                            : QStringLiteral(", want [%1]").arg(want.join(QStringLiteral(" | ")))));
    };
    tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 2, 10.0);
    tap.name = "M10 tap";
    tooling::Tool drill = tooling::makeDefaultTool(tooling::ToolType::Drill, 1, 10.0);
    drill.name = "Flat drill 10";
    // The project's own tools keep their order, renumbered from 10.
    QStringList own;
    probe.modify("Tools out of order", [&](doc::Project& p) {
        int number = 10;
        for (auto& t : p.tools.tools) {
            t.number = number++;
            own << QStringLiteral("T%1  %2").arg(t.number).arg(QString::fromStdString(t.name));
        }
        p.tools.tools.push_back(tap);
        p.tools.tools.push_back(drill);
    });
    waitFor(500); // the tree shows them
    const doc::Project& project = probe.document()->project();
    const QStringList want =
        QStringList{QStringLiteral("T1  Flat drill 10"), QStringLiteral("T2  M10 tap")} + own;
    std::vector<ocam::Uuid> added;
    for (const auto& t : project.tools.tools) {
        added.push_back(t.id);
    }
    expect(added.size() >= 2 && added[added.size() - 2] == tap.id && added.back() == drill.id,
           QStringLiteral("the project keeps the tap before the drill"));
    same(ProjectTreeProbe(*tree).toolLines(drill.id), want, QStringLiteral("project tree"));

    ToolLibraryDialog dialog(project.tools, ToolLibraryDialog::Mode::ProjectTools);
    dialog.setToolFilter({}); // a filter kept from an earlier run would hide tools
    dialog.show();
    waitFor(300);
    ToolLibraryDialogProbe d(dialog);
    same(d.toolLines(), want, QStringLiteral("project tools window"));
    d.clickHeader(0);
    waitFor(100);
    QStringList reversed = want;
    std::reverse(reversed.begin(), reversed.end());
    same(d.toolLines(), reversed, QStringLiteral("a click on T"));
    d.clickHeader(0);
    waitFor(100);
    same(d.toolLines(), want, QStringLiteral("a second click on T"));

    // The tap renumbered 99 goes last, and stays selected.
    expect(d.selectToolNumber(2) && d.currentToolName() == QStringLiteral("M10 tap"),
           QStringLiteral("T2 selected"));
    d.setCurrentNumber(99);
    waitFor(100);
    QStringList renumbered = want;
    renumbered.removeAt(1);
    renumbered << QStringLiteral("T99  M10 tap");
    same(d.toolLines(), renumbered, QStringLiteral("T2 renumbered 99"));
    expect(d.currentToolName() == QStringLiteral("M10 tap"),
           QStringLiteral("the tap still current: %1").arg(d.currentToolName()));
    std::vector<ocam::Uuid> kept;
    for (const auto& t : dialog.library().tools) {
        kept.push_back(t.id);
    }
    expect(kept == added, QStringLiteral("the window keeps the library's order"));
    dialog.hide();
    std::printf("tool order test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// Alt+7 while simulating an operation turned over on a 4th axis (#118), on the rotary project
/// with --select-setup: its operation becomes a facing turned over (Tilt 180°, A at 180°) under a
/// bar 4 mm wider than the shaft. With the machine fixed and with the part still (the machine
/// turned around it), Alt+7 looks at the machine from its isometric side with the machine's Z up
/// the view, and the view cube's top is the machine's top: the views follow the machine as it
/// stands, not the setup's WCS turned upside down with the work. Saves the window with the part
/// still to `png`. The exit code of the test.
int turnedOverSimTest(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    using ocam::Mat3;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto vec = [](const Vec3& v) {
        return QStringLiteral("(%1, %2, %3)")
            .arg(v.x(), 0, 'f', 3)
            .arg(v.y(), 0, 'f', 3)
            .arg(v.z(), 0, 'f', 3);
    };
    const ocam::gui::Command* isometric = window.commands().find(QStringLiteral("view.isometric"));
    const doc::Project& project = probe.document()->project();
    if (!isometric || project.setups.size() != 1 ||
        project.setups.front().machine != "generic-4axis-vmc" ||
        project.setups.front().operations.empty() || project.tools.tools.empty()) {
        std::fprintf(stderr, "the rotary project has one 4th-axis setup and an Alt+7 command\n");
        return 2;
    }
    const ocam::Uuid setupId = project.setups.front().id;
    probe.modify("Turn it over", [&](doc::Project& p) {
        doc::Setup& s = *p.findSetup(setupId);
        s.stock.diameter += 4.0; // 2 mm to face under the shaft
        const ocam::tooling::Tool& mill = p.tools.tools.front();
        doc::Operation o;
        o.name = "Under";
        o.type = "facing";
        o.toolId = mill.id;
        o.presetId = mill.presets.front().id;
        o.presetOverrides = s.operations.front().presetOverrides;
        o.orientation = doc::ToolOrientation::fromAngles({ocam::kPi, 0.0, 0.0});
        s.operations = {o};
    });
    const ocam::Uuid opId = probe.document()->project().setups.front().operations.front().id;
    QElapsedTimer timer;
    timer.start();
    waitFor(200);
    while ((probe.toolpathsBusy() || !probe.toolpath(opId)) && timer.elapsed() < 240000) {
        waitFor(50);
    }
    const auto path = probe.toolpath(opId);
    expect(path && !path->moves.empty(), QStringLiteral("the facing turned over generated"));
    if (!path || path->moves.empty()) {
        return 3;
    }
    // Selected, the operation shows its tool axis beside the setup's WCS triad, which stays.
    ocam::view::ProjectSceneOptions options;
    options.setup = setupId;
    options.operation = opId;
    const ocam::view::ProjectScene scene = ocam::view::projectScene(*probe.document(), options);
    expect(scene.wcs == probe.document()->project().setups.front().wcs && scene.toolAxis &&
               (scene.toolAxis->zAxis.normalized() + Vec3::UnitZ()).norm() < 1e-9 &&
               (scene.toolAxis->origin - scene.wcs->origin).norm() < 1e-9,
           QStringLiteral("the WCS triad stays, the tool axis points down from its origin"));
    probe.selectSetup(setupId);
    auto* sim = probe.simulationPanel();
    SimulationPanelProbe(*sim).setResolutionMm(1.0);
    window.simulateCurrentSetup();
    timer.restart();
    waitFor(200);
    while ((probe.simulationBusy() || !SimulationPanelProbe(*sim).hasSimulation()) &&
           timer.elapsed() < 300000) {
        waitFor(50);
    }
    sim->showPosition(0, path->moves.size() / 2);
    waitFor(1000);
    for (const bool fixed : {true, false}) {
        SimulationPanelProbe(*sim).setMachineFixed(fixed);
        waitFor(1000);
        view->snapView(V3d_Zneg, false);
        isometric->action->trigger();
        waitFor(1000);
        // The machine's axes in the view: as they are with the machine fixed; with the part still,
        // turned by A's half turn about X (either way round): what the views follow there shows
        // the table indexed to the operation.
        const Mat3 machine =
            fixed ? Mat3::Identity()
                  : Mat3(Eigen::AngleAxisd(ocam::kPi, Vec3::UnitX()).toRotationMatrix());
        const QString how = fixed ? QStringLiteral("machine fixed") : QStringLiteral("part still");
        const Vec3 want = -(machine * Vec3(1.0, -1.0, 1.0)).normalized();
        const Vec3 got = OcctViewProbe(*view).viewDirection();
        const Vec3 up = OcctViewProbe(*view).viewUp();
        expect((got - want).norm() < 1e-3 && up.dot(machine.col(2)) > 0.5,
               QStringLiteral("%1, Alt+7: looks along %2, up %3 (want %4, up %5)")
                   .arg(how, vec(got), vec(up), vec(want), vec(machine.col(2))));
        const Mat3 cube = OcctViewProbe(*view).cubeAxesInView();
        expect((cube.col(2) - machine.col(2)).norm() < 1e-6,
               QStringLiteral("%1: the view cube's top along %2").arg(how, vec(cube.col(2))));
        if (!fixed && !png.isEmpty()) {
            expect(grabWithView(window, *view).save(png), QStringLiteral("saved %1").arg(png));
        }
    }
    std::printf("turned over simulation test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// A mill setup whose WCS Z is the model's -Z (the part modelled upside down to how it is held,
/// #152), on sample_project with --select-setup: its WCS turned over about X on the generic 4-axis
/// VMC, its facing alone. With Machine fixed (the default) the simulation opens on the machine
/// upright, the camera's up along the machine's +Z. Machine fixed off and on, the machine hidden
/// and shown again, and the simulation closed, carry the camera with the frame of the view: it
/// looks along the same direction on the machine and the machine's +Z stays up. Saves the window
/// as the simulation opens to `png`. The exit code of the test.
int flippedWcsSimTest(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    using ocam::Mat3;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto vec = [](const Vec3& v) {
        return QStringLiteral("(%1, %2, %3)")
            .arg(v.x(), 0, 'f', 3)
            .arg(v.y(), 0, 'f', 3)
            .arg(v.z(), 0, 'f', 3);
    };
    const doc::Project& project = probe.document()->project();
    if (project.setups.size() != 1 || project.setups.front().operations.empty() ||
        project.setups.front().operations.front().type != "facing") {
        std::fprintf(stderr, "the sample project has one setup, its facing first\n");
        return 2;
    }
    const ocam::Uuid setupId = project.setups.front().id;
    probe.modify("Turn the WCS over", [&](doc::Project& p) {
        doc::Setup& s = *p.findSetup(setupId);
        s.machine = "generic-4axis-vmc"; // the generic 3-axis VMC has no parts to show
        s.wcs.xAxis = Vec3::UnitX();
        s.wcs.zAxis = -Vec3::UnitZ();
        s.stock.offsetTop = 2.0; // stock to face on either end of the model's Z
        s.stock.offsetBottom = 2.0;
        s.operations.resize(1);
    });
    const ocam::Uuid opId = probe.document()->project().setups.front().operations.front().id;
    QElapsedTimer timer;
    timer.start();
    waitFor(200);
    while ((probe.toolpathsBusy() || !probe.toolpath(opId)) && timer.elapsed() < 240000) {
        waitFor(50);
    }
    const auto path = probe.toolpath(opId);
    expect(path && !path->moves.empty(), QStringLiteral("the facing generated"));
    if (!path || path->moves.empty()) {
        return 3;
    }
    // Selected, then double-clicked in the tree, the main view looks with the tool axis up: the
    // model's -Z.
    probe.selectOperationById(opId);
    waitFor(200);
    if (const auto point =
            ProjectTreeProbe(*probe.tree())
                .itemPoint(static_cast<int>(ocam::gui::Selection::Kind::Operation), opId)) {
        ProjectTreeProbe(*probe.tree()).doubleClick(*point);
    }
    waitFor(1000);
    expect(OcctViewProbe(*view).viewUp().z() < -0.5,
           QStringLiteral("double-clicked, up %1 is the model's -Z")
               .arg(vec(OcctViewProbe(*view).viewUp())));

    auto* sim = probe.simulationPanel();
    // The machine shown and fixed as the simulation opens, whatever an earlier run left in the
    // settings.
    SimulationPanelProbe(*sim).setMachineShown(true);
    SimulationPanelProbe(*sim).setMachineFixed(true);
    SimulationPanelProbe(*sim).setResolutionMm(1.0);
    window.simulateCurrentSetup();
    timer.restart();
    waitFor(200);
    while ((probe.simulationBusy() || !SimulationPanelProbe(*sim).hasSimulation()) &&
           timer.elapsed() < 300000) {
        waitFor(50);
    }
    sim->showPosition(0, path->moves.size() / 2);
    waitFor(1000);

    // The view cube stands as the machine does (generic VMC: Z up, front at -Y): its columns are
    // the machine's axes in the view. The camera in those axes must not change when the frame of
    // the view does.
    const auto inMachine = [&] {
        const Mat3 machine = OcctViewProbe(*view).cubeAxesInView();
        return std::pair{Vec3(machine.transpose() * OcctViewProbe(*view).viewDirection()),
                         Vec3(machine.transpose() * OcctViewProbe(*view).viewUp())};
    };
    const auto upright = [&](const QString& how) {
        const Mat3 machine = OcctViewProbe(*view).cubeAxesInView();
        const Vec3 up = OcctViewProbe(*view).viewUp();
        expect(up.dot(machine.col(2)) > 0.5, QStringLiteral("%1: up %2, the machine's +Z %3")
                                                 .arg(how, vec(up), vec(machine.col(2))));
    };
    upright(QStringLiteral("simulation opens, machine fixed"));
    expect((OcctViewProbe(*view).cubeAxesInView() - Mat3::Identity()).norm() < 1e-6,
           QStringLiteral("machine fixed: the view is the machine's frame"));
    if (!png.isEmpty()) {
        expect(grabWithView(window, *view).save(png), QStringLiteral("saved %1").arg(png));
    }
    const auto [direction, up] = inMachine();
    Mat3 machineInProject = Mat3::Identity();
    const auto carried = [&](const QString& how) {
        upright(how);
        const auto [d, u] = inMachine();
        expect((d - direction).norm() < 1e-3 && (u - up).norm() < 1e-3,
               QStringLiteral("%1: looks along %2 on the machine, up %3 (was %4, up %5)")
                   .arg(how, vec(d), vec(u), vec(direction), vec(up)));
    };
    SimulationPanelProbe(*sim).setMachineFixed(false);
    waitFor(1000);
    machineInProject = OcctViewProbe(*view).cubeAxesInView();
    expect(machineInProject.col(2).z() < -0.5,
           QStringLiteral("part still: the machine's +Z is the model's -Z"));
    carried(QStringLiteral("machine fixed off"));
    SimulationPanelProbe(*sim).setMachineFixed(true);
    waitFor(1000);
    carried(QStringLiteral("machine fixed on again"));
    SimulationPanelProbe(*sim).setMachineShown(false);
    waitFor(1000);
    carried(QStringLiteral("machine hidden"));
    SimulationPanelProbe(*sim).setMachineShown(true);
    waitFor(1000);
    carried(QStringLiteral("machine shown again"));

    // Closed, the main view is the project's frame again, the camera carried back to it.
    sim->closeSimulation();
    waitFor(1000);
    const Vec3 d = OcctViewProbe(*view).viewDirection();
    const Vec3 u = OcctViewProbe(*view).viewUp();
    expect((d - machineInProject * direction).norm() < 1e-3 &&
               (u - machineInProject * up).norm() < 1e-3,
           QStringLiteral("closed: looks along %1, up %2 (want %3, up %4)")
               .arg(vec(d), vec(u), vec(machineInProject * direction), vec(machineInProject * up)));
    std::printf("flipped WCS simulation test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// A double-click on an operation in the tree orients the view to its tool axis (#129, #448), on
/// the rotary project with --select-setup: its operations become a facing ("Top") and the same
/// facing turned over (Tilt 180°, "Under"). A plain click from one to the other, the arrow keys and
/// selecting from code never move the view, nor change its up, zoom or pan. A double-click on Under
/// looks from the machine's isometric side in its own axes, its tool axis up the view; editing it
/// leaves the view, turning it turns the view again, and a double-click on Top gives Alt+7's view.
/// Saves the window after a plain click on Under to `<prefix>_click.png` and after a double-click
/// on it to `<prefix>_double.png`. The exit code of the test.
int toolpathOrientTest(ocam::gui::MainWindow& window, const QString& prefix) {
    namespace doc = ocam::document;
    using ocam::Mat3;
    using ocam::Uuid;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto vec = [](const Vec3& v) {
        return QStringLiteral("(%1, %2, %3)")
            .arg(v.x(), 0, 'f', 3)
            .arg(v.y(), 0, 'f', 3)
            .arg(v.z(), 0, 'f', 3);
    };
    const ocam::gui::Command* isometric = window.commands().find(QStringLiteral("view.isometric"));
    const doc::Project& project = probe.document()->project();
    if (!isometric || project.setups.size() != 1 || project.setups.front().operations.empty() ||
        project.tools.tools.empty()) {
        std::fprintf(stderr, "the rotary project has one setup with an operation\n");
        return 2;
    }
    const Uuid setupId = project.setups.front().id;
    const Uuid topId = Uuid::generate();
    const Uuid underId = Uuid::generate();
    probe.modify("Top and under", [&](doc::Project& p) {
        doc::Setup& s = *p.findSetup(setupId);
        const ocam::tooling::Tool& mill = p.tools.tools.front();
        doc::Operation o;
        o.type = "facing";
        o.toolId = mill.id;
        o.presetId = mill.presets.front().id;
        o.presetOverrides = s.operations.front().presetOverrides;
        o.id = topId;
        o.name = "Top";
        doc::Operation under = o;
        under.id = underId;
        under.name = "Under";
        under.orientation = doc::ToolOrientation::fromAngles({ocam::kPi, 0.0, 0.0});
        s.operations = {o, under};
    });
    waitFor(200);
    // Where the view should look from and what is up, as OcctView::snapIsometric turns it: the
    // machine's isometric view in the operation's axes (the setup's without an orientation).
    const auto expected = [&](const Uuid& opId) {
        ocam::view::ProjectSceneOptions options;
        options.setup = setupId;
        options.operation = opId;
        const ocam::view::ProjectScene scene = ocam::view::projectScene(*probe.document(), options);
        const Mat3 axes =
            scene.toolAxis ? Mat3(scene.toolAxis->normalized().toParent().linear()) : scene.frame;
        const Mat3 world = axes * scene.standing;
        const gp_Dir proj = V3d::GetProjAxis(ocam::view::isometricView(scene.isometric));
        return std::pair{Vec3(-(world * Vec3(proj.X(), proj.Y(), proj.Z())).normalized()),
                         Vec3(world.col(2))};
    };
    const auto looks = [&](const std::pair<Vec3, Vec3>& want) {
        const Vec3 got = OcctViewProbe(*view).viewDirection();
        const Vec3 up = OcctViewProbe(*view).viewUp();
        return (got - want.first).norm() < 1e-3 && up.dot(want.second) > 0.5;
    };
    const auto where = [&] {
        return QStringLiteral("looks along %1, up %2")
            .arg(vec(OcctViewProbe(*view).viewDirection()), vec(OcctViewProbe(*view).viewUp()));
    };
    ocam::gui::ProjectTree* tree = probe.tree();
    const int operationKind = static_cast<int>(ocam::gui::Selection::Kind::Operation);
    // A click, or with `twice` a double-click, on an operation's line in the tree.
    const auto click = [&](const Uuid& id, bool twice = false) {
        const auto point = ProjectTreeProbe(*tree).itemPoint(operationKind, id);
        if (!point) {
            return false;
        }
        if (twice) {
            ProjectTreeProbe(*tree).doubleClick(*point);
        } else {
            ProjectTreeProbe(*tree).click(*point);
        }
        waitFor(1000); // a turn is animated
        return tree->selection().kind == ocam::gui::Selection::Kind::Operation &&
               tree->selection().id == id;
    };
    const auto name = [&](const Uuid& id) {
        return id == underId ? QStringLiteral("Under") : QStringLiteral("Top");
    };
    // The camera: where it looks along and at, its up and its zoom.
    struct Camera {
        Vec3 direction, up, centre;
        double scale = 0.0;
    };
    const auto camera = [&] {
        const OcctViewProbe v(*view);
        return Camera{v.viewDirection(), v.viewUp(), v.viewCentre(), v.viewScale()};
    };
    // Looking from below, zoomed in and panned off the middle, as a user may leave the view.
    const auto snapBottom = [&] {
        view->snapView(V3d_Zneg, false);
        waitFor(200);
        const Camera fitted = camera();
        OcctViewProbe(*view).setViewCentreAndScale(fitted.centre + Vec3(7.0, -5.0, 0.0),
                                                   fitted.scale * 0.6);
        waitFor(200);
        return camera();
    };
    const auto stays = [&](const Camera& before) {
        const Camera now = camera();
        return (now.direction - before.direction).norm() < 1e-6 &&
               (now.up - before.up).norm() < 1e-6 && (now.centre - before.centre).norm() < 1e-6 &&
               std::abs(now.scale - before.scale) <= 1e-9 * before.scale;
    };
    const Vec3 setupZ = project.setups.front().wcs.zAxis.normalized();

    // A click from one operation to the other never moves the view (#448).
    probe.selectSetup(setupId);
    waitFor(200);
    for (const Uuid& id : {topId, underId, topId, underId}) {
        const Camera before = snapBottom();
        const bool selected = click(id);
        expect(selected && stays(before),
               QStringLiteral("click, %1 selected: the view stays (%2)").arg(name(id), where()));
    }
    if (!prefix.isEmpty()) {
        // From the front, as the user left the view: a click from Top to Under keeps it.
        view->snapView(V3d_Yneg, false);
        waitFor(200);
        const Camera front = camera();
        const bool clicked = click(topId) && click(underId);
        expect(clicked && stays(front),
               QStringLiteral("click from the front, Top then Under: the view stays (%1)")
                   .arg(where()));
        expect(grabWithView(window, *view).save(prefix + QStringLiteral("_click.png")),
               QStringLiteral("saved %1_click.png").arg(prefix));
    }
    // Nor do the arrow keys, nor a selection made from code.
    {
        const Camera before = snapBottom();
        tree->setFocus();
        QKeyEvent up(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
        QApplication::sendEvent(tree, &up);
        waitFor(1000);
        expect(tree->selection().id == topId && stays(before),
               QStringLiteral("up arrow, Top selected: the view stays (%1)").arg(where()));
        probe.selectOperationById(underId);
        waitFor(1000);
        expect(stays(before),
               QStringLiteral("Under selected from code: the view stays (%1)").arg(where()));
    }

    // A double-click turns the view to the operation's tool axis, on the one already selected
    // too (Under is).
    snapBottom();
    expect(click(underId, true) && looks(expected(underId)) &&
               OcctViewProbe(*view).viewUp().dot(setupZ) < -0.5,
           QStringLiteral("double-click, Under: its tool axis up the view, the setup's Z down (%1)")
               .arg(where()));
    if (!prefix.isEmpty()) {
        expect(grabWithView(window, *view).save(prefix + QStringLiteral("_double.png")),
               QStringLiteral("saved %1_double.png").arg(prefix));
    }
    // Editing or regenerating the selected operation leaves the view where the user put it.
    const Camera bottom = snapBottom();
    probe.modify("Rename", [&](doc::Project& p) { p.findOperation(underId)->name = "Under 2"; });
    probe.regenerateToolpaths(setupId);
    waitFor(1000);
    expect(stays(bottom),
           QStringLiteral("Under edited and regenerated: the view stays (%1)").arg(where()));
    // Turning the selected operation turns the view to its new tool axis.
    probe.modify("Turn", [&](doc::Project& p) {
        p.findOperation(underId)->orientation =
            doc::ToolOrientation::fromAngles({ocam::kPi / 2.0, 0.0, 0.0});
    });
    waitFor(1000);
    expect(looks(expected(underId)),
           QStringLiteral("Under turned to Tilt 90°: the view turns to it (%1)").arg(where()));
    probe.modify("Turn over", [&](doc::Project& p) {
        p.findOperation(underId)->orientation =
            doc::ToolOrientation::fromAngles({ocam::kPi, 0.0, 0.0});
    });
    waitFor(1000);
    // An operation without an orientation: the view as Alt+7 shows it.
    snapBottom();
    const bool topClicked = click(topId, true);
    const Vec3 topDirection = OcctViewProbe(*view).viewDirection();
    const Vec3 topUp = OcctViewProbe(*view).viewUp();
    isometric->action->trigger();
    waitFor(1000);
    expect(topClicked && looks(expected(topId)) &&
               (topDirection - OcctViewProbe(*view).viewDirection()).norm() < 1e-3 &&
               topUp.dot(setupZ) > 0.5,
           QStringLiteral("double-click, Top: Alt+7's view, the setup's Z up (looks along %1, "
                          "up %2)")
               .arg(vec(topDirection), vec(topUp)));
    // A double-click on the operation already selected turns the view back to it.
    snapBottom();
    expect(click(topId, true) && looks(expected(topId)),
           QStringLiteral("double-click, Top again: the view turns to it (%1)").arg(where()));
    // And a click after it still leaves the view.
    const Camera before = snapBottom();
    expect(click(underId) && stays(before),
           QStringLiteral("click after a double-click, Under: the view stays (%1)").arg(where()));
    std::printf("toolpath orient test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// The side a machine's isometric view looks from (#80, DL-0107), on the rotary project with two
/// 3-axis setups added: one on the generic mill (front right) and one on a copy of it in the
/// project set to front left. On each: Alt+7 looks from top, front and the machine's side, Alt+8
/// from the opposite corner behind, both with Z up the view; switching to the other machine's
/// setup turns the view to its isometric view, as does a double-click on the setup (#79). The two
/// Alt+7 cameras mirror each other across the front view. The exit code of the test.
int isometricSideTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using ocam::Uuid;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    ocam::gui::ProjectTree* tree = probe.tree();
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto vec = [](const Vec3& v) {
        return QStringLiteral("(%1, %2, %3)")
            .arg(v.x(), 0, 'f', 3)
            .arg(v.y(), 0, 'f', 3)
            .arg(v.z(), 0, 'f', 3);
    };
    const ocam::gui::Command* isometric = window.commands().find(QStringLiteral("view.isometric"));
    const ocam::gui::Command* rear = window.commands().find(QStringLiteral("view.rearIsometric"));
    const doc::Project& project = probe.document()->project();
    if (!isometric || !rear || project.setups.size() != 1) {
        std::fprintf(stderr, "the rotary project has one setup, and Alt+7 and Alt+8 commands\n");
        return 2;
    }
    const Uuid rotaryId = project.setups.front().id;
    const Uuid rightId = Uuid::generate();
    const Uuid leftId = Uuid::generate();
    probe.modify("Left and right", [&](doc::Project& p) {
        ocam::machine::Machine left = *ocam::machine::builtinMachine("generic-3axis-vmc");
        left.id = "left-mill";
        left.name = "Mill seen from the left";
        left.orientation = ocam::machine::defaultOrientation(left.kinematics);
        left.orientation->isometric = ocam::machine::IsometricSide::FrontLeft;
        p.machines.push_back(left);
        const auto add = [&](const Uuid& id, const char* name, const char* machine) {
            doc::Setup s = *p.findSetup(rotaryId);
            s.id = id;
            s.name = name;
            s.machine = machine;
            s.wcs = doc::Frame{};
            s.operations.clear();
            p.setups.push_back(s);
        };
        add(rightId, "Right", "generic-3axis-vmc");
        add(leftId, "Left", "left-mill");
    });
    waitFor(1000); // the tree shows them
    // Where the camera looks (from the eye towards the work), in the project's (and here the
    // machine's) axes.
    const auto looks = [&](const Vec3& eye, const QString& what) {
        const Vec3 got = OcctViewProbe(*view).viewDirection();
        const Vec3 up = OcctViewProbe(*view).viewUp();
        const Vec3 want = -eye.normalized();
        expect((got - want).norm() < 1e-3 && up.z() > 0.5,
               QStringLiteral("%1: looks along %2, up %3 (want %4)")
                   .arg(what, vec(got), vec(up), vec(want)));
        return got;
    };
    const auto click = [&](const Uuid& id, bool twice) {
        const auto point = ProjectTreeProbe(*tree).setupPoint(id);
        if (!point) {
            expect(false, QStringLiteral("the setup's line in the tree"));
            return;
        }
        if (twice) {
            ProjectTreeProbe(*tree).doubleClick(*point);
        } else {
            ProjectTreeProbe(*tree).click(*point);
        }
        waitFor(1000);
    };
    const auto key = [&](const ocam::gui::Command* command) {
        view->snapView(V3d_Zneg, false);
        command->action->trigger();
        waitFor(1000);
    };

    // Front right: the generic mill, as before.
    click(rightId, false);
    key(isometric);
    const Vec3 rightIso = looks(Vec3(1.0, -1.0, 1.0), QStringLiteral("front right, Alt+7"));
    key(rear);
    looks(Vec3(-1.0, 1.0, 1.0), QStringLiteral("front right, Alt+8"));

    // Front left: a change of machine turns the view to its isometric view.
    view->snapView(V3d_Zneg, false);
    click(leftId, false);
    looks(Vec3(-1.0, -1.0, 1.0), QStringLiteral("front left, on switching to its setup"));
    key(isometric);
    const Vec3 leftIso = looks(Vec3(-1.0, -1.0, 1.0), QStringLiteral("front left, Alt+7"));
    key(rear);
    looks(Vec3(1.0, 1.0, 1.0), QStringLiteral("front left, Alt+8"));
    expect(std::abs(leftIso.x() + rightIso.x()) < 1e-3 &&
               std::abs(leftIso.y() - rightIso.y()) < 1e-3 &&
               std::abs(leftIso.z() - rightIso.z()) < 1e-3,
           QStringLiteral("the two Alt+7 cameras mirror each other: %1 and %2")
               .arg(vec(leftIso), vec(rightIso)));

    // A double-click on a setup shows its machine's isometric view (#79).
    view->snapView(V3d_Zneg, false);
    click(rightId, true);
    looks(Vec3(1.0, -1.0, 1.0), QStringLiteral("front right, double-clicked"));
    view->snapView(V3d_Zneg, false);
    click(leftId, true);
    looks(Vec3(-1.0, -1.0, 1.0), QStringLiteral("front left, double-clicked"));
    std::printf("isometric side test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// A child widget of the window by object name, of the pages shown now (not one being replaced).
template <typename T> T* namedChild(QWidget& root, const QString& name) {
    for (T* w : root.findChildren<T*>(name)) {
        if (!w->isHidden()) {
            return w;
        }
    }
    return nullptr;
}

/// The project's lock file while a window has it open (ADR-0010 section 3; --lock-test). The
/// exit code of the test: 0 when all hold, 15 otherwise.
/// Where the dome project's spherical face shows in a view seen from the top and fitted to what
/// it draws: a tenth of the view's height below the centre, clear of the dome's pole. The pole,
/// a zero-length edge, is the centre itself when nothing but the part and stock is drawn, as
/// while a pick waits (toolpaths held off, #196).
QPoint domeFacePoint(const ocam::gui::OcctView& view) {
    return view.rect().center() + QPoint(0, view.height() / 10);
}

/// A height measured from a picked face (#89), on the dome project's 3D roughing (operation 0,
/// which selects no geometry): its Bottom list offers "Picked face / edge…" last. Chosen with
/// nothing selected, it waits for a pick; Esc puts the list back and changes nothing. Chosen
/// again, a face picked in the view from the top sets the height from it. Then, with that face
/// still selected, the list back on Bottom of part and the option chosen once more, the
/// selection is cleared and a pick waits (#437). The exit code of the test.
int heightPickTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using doc::HeightRef;
    MainWindowProbe probe(window);
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    const auto op = [&]() -> const doc::Operation& {
        return probe.document()->project().setups.front().operations.front();
    };
    if (!panel || op().type != "zlevel_rough") {
        std::fprintf(stderr, "the dome project's first operation is a 3D roughing\n");
        return 2;
    }
    probe.selectOperation(0);
    waitFor(500);
    const auto bottom = [&] {
        return PropertyPanelProbe(*panel).heightFrom(QStringLiteral("bottom"));
    };
    const auto shown = [&] {
        QComboBox* list = bottom();
        return list ? static_cast<HeightRef>(list->currentData().toInt()) : HeightRef::Default;
    };
    const QString option =
        QCoreApplication::translate("ocam::gui::PropertyPanel", "Picked face / edge…");
    const doc::HeightSetting before = doc::effectiveHeights(op()).bottom;
    // Every row offers it, last.
    for (const char* row : {"clearance", "retract", "feed", "top", "bottom"}) {
        QComboBox* list = PropertyPanelProbe(*panel).heightFrom(QString::fromLatin1(row));
        const bool last =
            list && list->count() > 0 &&
            list->itemData(list->count() - 1).toInt() == static_cast<int>(HeightRef::Picked) &&
            list->itemText(list->count() - 1) == option;
        std::printf("%s row offers it last: %s\n", row, last ? "ok" : "FAILED");
        failed += last ? 0 : 1;
    }
    expect(bottom() && bottom()->findData(static_cast<int>(HeightRef::Geometry)) < 0,
           "no Selected geometry (the operation selects none)");
    const auto choose = [&] {
        if (QComboBox* list = bottom()) {
            list->setCurrentIndex(list->findData(static_cast<int>(HeightRef::Picked)));
        }
        waitFor(500);
    };

    // Nothing selected: it waits; Esc cancels.
    view->selectShapes({}); // nothing selected
    waitFor(200);
    choose();
    expect(PropertyPanelProbe(*panel).pendingPick() == QStringLiteral("height4"),
           "choosing it waits for a pick");
    expect(shown() == HeightRef::Picked, "the list shows it while the pick waits");
    expect(doc::effectiveHeights(op()).bottom.from == before.from, "nothing changed yet");
    QAction* escape = nullptr;
    for (QAction* a : window.actions()) {
        if (a->shortcut() == QKeySequence(Qt::Key_Escape)) {
            escape = a;
        }
    }
    expect(escape != nullptr, "Esc cancels a pick");
    if (escape) {
        escape->trigger();
    }
    waitFor(500);
    const doc::HeightSetting cancelled = doc::effectiveHeights(op()).bottom;
    expect(PropertyPanelProbe(*panel).pendingPick().isEmpty(), "cancelled: no pick waits");
    expect(cancelled.from == before.from && cancelled.offset == before.offset && !cancelled.shape,
           "cancelled: the height is unchanged");
    expect(shown() == before.from, "cancelled: the list shows the reference again");

    // Chosen again, then a face picked from the top.
    choose();
    view->snapView(V3d_Zpos, false);
    const QString picked = OcctViewProbe(*view).pickAt(domeFacePoint(*view));
    emit view->selectionChanged(picked); // as a click in the view does
    std::printf("picked: %s\n", picked.toUtf8().constData());
    waitFor(1000);
    const doc::HeightSetting set = doc::effectiveHeights(op()).bottom;
    expect(set.from == HeightRef::Picked && set.shape &&
               set.shape->type == ocam::cad::SubShapeType::Face && set.offset == before.offset,
           "picked: the height is measured from the face");
    expect(PropertyPanelProbe(*panel).pendingPick().isEmpty(), "picked: no pick waits");
    expect(shown() == HeightRef::Picked, "picked: the list shows the picked face");
    try {
        const auto& setup = probe.document()->project().setups.front();
        const doc::OperationHeightValues hv = doc::operationHeights(*probe.document(), setup, op());
        std::printf("bottom height: %.3f\n", hv.bottom.value_or(-1.0e9));
        expect(hv.bottom.has_value(), "picked: the bottom height resolves");
    } catch (const std::exception& e) {
        std::printf("bottom height: %s\n", e.what());
        expect(false, "picked: the bottom height resolves");
    }

    // The face still selected: back to Bottom of part, then the option waits all the same.
    if (QComboBox* list = bottom()) {
        list->setCurrentIndex(list->findData(static_cast<int>(HeightRef::PartBottom)));
    }
    waitFor(500);
    expect(doc::effectiveHeights(op()).bottom.from == HeightRef::PartBottom,
           "Bottom of part chosen");
    expect(!view->selectedShapes().empty(), "the face is still selected");
    choose();
    expect(doc::effectiveHeights(op()).bottom.from == HeightRef::PartBottom,
           "with a face selected: not used (#437)");
    expect(PropertyPanelProbe(*panel).pendingPick() == QStringLiteral("height4"),
           "with a face selected: a pick waits");
    expect(view->selectedShapes().empty(), "with a face selected: the selection is cleared");
    if (escape) {
        escape->trigger();
    }
    waitFor(500);
    return failed == 0 ? 0 : 6;
}

/// The heights in the view and a picked height's chip (#195), on the dome project's 3D roughing
/// (operation 0). Its Heights tab shows five planes (clearance, retract, feed, top, bottom), at
/// the values the heights resolve to, each labelled with its value; a changed offset moves its
/// plane; hovering a row emphasises its plane; the planes go while a pick waits and when another
/// tab is shown. A Bottom picked on a face shows a chip naming the face and its Z; hovering the
/// chip or clicking it highlights the face without selecting it; its × clears the pick in one
/// undo step, back to the type's default reference with the offset kept; a face no longer in
/// the model shows the chip as missing. With `png`, saves the view while the chip highlights
/// the face, the toolpaths hidden. The exit code of the test.
int heightChipTest(ocam::gui::MainWindow& window, const QString& png) {
    namespace doc = ocam::document;
    using doc::HeightRef;
    MainWindowProbe probe(window);
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto op = [&]() -> const doc::Operation& {
        return probe.document()->project().setups.front().operations.front();
    };
    const auto setup = [&]() -> const doc::Setup& {
        return probe.document()->project().setups.front();
    };
    const auto& setups = probe.document()->project().setups;
    if (!panel || setups.empty() || setups.front().operations.empty() ||
        op().type != "zlevel_rough") {
        std::fprintf(stderr, "the dome project's first operation is a 3D roughing\n");
        return 2;
    }
    probe.selectOperation(0);
    waitFor(500);
    if (!showOperationTab(window, QStringLiteral("heights"))) {
        std::fprintf(stderr, "no Heights tab\n");
        return 2;
    }
    waitFor(300);
    const auto unit = [&] {
        return probe.document()->project().displayUnit;
    };
    const auto planes = [&] {
        return OcctViewProbe(*view).heightPlanes();
    };
    // Each plane's height in the operation's frame, from its outline's first point.
    const auto planeZ = [&](const ocam::view::HeightPlane& p) {
        const ocam::Transform3 toFrame =
            doc::operationSetup(setup(), op()).wcs.toParent().inverse();
        return p.outlines.empty() || p.outlines.front().empty()
                   ? -1.0e9
                   : (toFrame * p.outlines.front().front()).z();
    };
    const auto checkValues = [&](const char* when) {
        const std::vector<ocam::view::HeightPlane> shown = planes();
        expect(shown.size() == 5,
               std::string(when) + ": five planes (" + std::to_string(shown.size()) + ")");
        doc::OperationHeightValues hv;
        try {
            hv = doc::operationHeights(*probe.document(), setup(), op());
        } catch (const std::exception& e) {
            std::printf("heights: %s\n", e.what());
            expect(false, std::string(when) + ": the heights resolve");
            return;
        }
        const std::vector<std::pair<const char*, double>> want = {
            {"Clearance", hv.clearance},
            {"Retract", hv.retract},
            {"Feed", hv.feed.value_or(-1.0e9)},
            {"Top", hv.top.value_or(-1.0e9)},
            {"Bottom", hv.bottom.value_or(-1.0e9)}};
        for (std::size_t i = 0; i < want.size() && i < shown.size(); ++i) {
            const auto& p = shown[i];
            const std::string label =
                QStringLiteral("%1 %2")
                    .arg(QString::fromLatin1(want[i].first),
                         ocam::gui::formatLength(want[i].second, unit(), false))
                    .toStdString();
            std::printf("  %s at %.3f\n", p.label.c_str(), planeZ(p));
            bool flat = !p.outlines.empty();
            for (const auto& loop : p.outlines) {
                for (const ocam::Vec3& v : loop) {
                    const ocam::Transform3 toFrame =
                        doc::operationSetup(setup(), op()).wcs.toParent().inverse();
                    flat = flat && std::abs((toFrame * v).z() - want[i].second) < 1e-6;
                }
            }
            expect(flat && p.label == label,
                   std::string(when) + ": " + want[i].first + " plane at its value");
        }
    };

    // Five planes at the values shown.
    checkValues("Heights tab");
    const std::vector<ocam::view::HeightPlane> first = planes();
    bool coloured = first.size() == 5;
    for (std::size_t i = 0; coloured && i < first.size(); ++i) {
        for (std::size_t j = i + 1; j < first.size(); ++j) {
            coloured = coloured && first[i].colour != first[j].colour;
        }
    }
    expect(coloured, "each plane has its own colour");
    expect(OcctViewProbe(*view).heightPresentationsDisplayed() == 10,
           "the view displays their outlines and labels");

    // An offset changed: its plane follows.
    auto* clearanceOffset =
        panel->findChild<ocam::gui::LengthSpinBox*>(QStringLiteral("heightOffset_clearance"));
    expect(clearanceOffset != nullptr, "the Clearance row has an offset");
    const double clearanceBefore = first.empty() ? 0.0 : planeZ(first.front());
    if (clearanceOffset) {
        clearanceOffset->setMm(clearanceOffset->mm() + 7.5);
    }
    waitFor(500);
    checkValues("offset changed");
    expect(!planes().empty() && std::abs(planeZ(planes().front()) - clearanceBefore - 7.5) < 1e-6,
           "the Clearance plane moved up 7.5 mm");

    // Hovering a row emphasises its plane.
    QComboBox* retract = PropertyPanelProbe(*panel).heightFrom(QStringLiteral("retract"));
    if (retract) {
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(retract, &enter);
    }
    waitFor(100);
    {
        const auto shown = planes();
        expect(shown.size() == 5 && shown[1].emphasized && !shown[0].emphasized &&
                   !shown[2].emphasized,
               "hovering the Retract row emphasises its plane alone");
    }
    if (retract) {
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(retract, &leave);
    }
    waitFor(100);
    {
        const auto shown = planes();
        expect(std::none_of(shown.begin(), shown.end(), [](const auto& p) { return p.emphasized; }),
               "leaving the row: none emphasised");
    }

    // Another tab: none; back: again.
    showOperationTab(window, QStringLiteral("settings"));
    waitFor(200);
    expect(planes().empty() && OcctViewProbe(*view).heightPresentationsDisplayed() == 0,
           "another tab: no planes");
    showOperationTab(window, QStringLiteral("heights"));
    waitFor(200);
    expect(planes().size() == 5, "the Heights tab again: the planes");

    // The Properties dock closed: none; opened again: back.
    QDockWidget* dock = nullptr;
    for (QWidget* w = panel->parentWidget(); w && !dock; w = w->parentWidget()) {
        dock = qobject_cast<QDockWidget*>(w);
    }
    expect(dock != nullptr, "the panel is in a dock");
    if (dock) {
        dock->hide();
        waitFor(200);
        expect(planes().empty(), "the dock closed: no planes");
        dock->show();
        waitFor(200);
        expect(planes().size() == 5, "the dock opened again: the planes");
    }

    // A pick waits: none. Picked from the top: the chip.
    QComboBox* bottomList = PropertyPanelProbe(*panel).heightFrom(QStringLiteral("bottom"));
    view->selectShapes({});
    waitFor(200);
    if (bottomList) {
        bottomList->setCurrentIndex(bottomList->findData(static_cast<int>(HeightRef::Picked)));
    }
    waitFor(500);
    expect(PropertyPanelProbe(*panel).pendingPick() == QStringLiteral("height4"),
           "Picked face / edge…: a pick waits");
    expect(planes().empty(), "while a pick waits: no planes");
    view->snapView(V3d_Zpos, false);
    // A face seen from the top: the centre first, then around it (an edge can lie under the
    // centre, as the toolpaths, hidden while a pick waits, no longer cover it).
    QString picked;
    const QPoint centre = view->rect().center();
    for (const QPoint step : {QPoint(0, 0), QPoint(1, 1), QPoint(-1, 1), QPoint(2, 0), QPoint(0, 2),
                              QPoint(-2, -1), QPoint(3, 2)}) {
        picked = OcctViewProbe(*view).pickAt(centre + step * (view->width() / 16));
        if (picked.startsWith(QStringLiteral("Face"))) {
            break;
        }
    }
    std::printf("pick: %s\n", picked.toUtf8().constData());
    emit view->selectionChanged(picked); // as a click in the view does
    waitFor(1000);
    const doc::HeightSetting set = doc::effectiveHeights(op()).bottom;
    expect(set.from == HeightRef::Picked && set.shape, "the Bottom is measured from a face");
    expect(planes().size() == 5, "picked: the planes again");
    checkValues("picked");

    auto* chip = panel->findChild<QFrame*>(QStringLiteral("heightChip_bottom"));
    auto* chipName = panel->findChild<QToolButton*>(QStringLiteral("heightChipName_bottom"));
    expect(chip && chipName, "the Bottom row shows a chip");
    expect(!panel->findChild<QFrame*>(QStringLiteral("heightChip_top")),
           "no chip on rows that pick nothing");
    if (chipName) {
        std::printf("chip: %s\n", chipName->text().toUtf8().constData());
        const double z =
            set.shape ? (doc::modelToWcs(*probe.document()->project().findModel(set.shape->modelId),
                                         doc::operationSetup(setup(), op())) *
                         set.shape->signature.centroid)
                            .z()
                      : 0.0;
        expect(chipName->text().startsWith(QStringLiteral("Face ")) &&
                   chipName->text().contains(QStringLiteral("Z ") +
                                             ocam::gui::formatLength(z, unit(), true)),
               "the chip names the face and its Z");
    }

    // Hover and click highlight the face without selecting it.
    view->selectShapes({});
    waitFor(200);
    const auto highlighted = [&] {
        return OcctViewProbe(*view).highlightedShapes();
    };
    expect(highlighted() == 0, "nothing highlighted at first");
    if (chip) {
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(chip, &enter);
    }
    waitFor(200);
    expect(highlighted() == 1 && view->selectedShapes().empty(),
           "hovering the chip highlights the face, selecting nothing");
    if (chip) {
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(chip, &leave);
    }
    waitFor(200);
    expect(highlighted() == 0, "leaving the chip: no highlight");
    if (chipName) {
        chipName->click();
    }
    waitFor(200);
    expect(highlighted() == 1 && view->selectedShapes().empty(),
           "clicking the chip highlights the face, selecting nothing");
    if (chip) {
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(chip, &leave);
    }
    waitFor(200);
    expect(highlighted() == 1, "clicked: it stays highlighted when the mouse leaves");
    if (!png.isEmpty()) {
        // The planes and the face, without the toolpaths over them.
        const auto trigger = [&](const char* id) {
            if (const auto* c = window.commands().find(QString::fromLatin1(id))) {
                c->action->trigger();
            }
        };
        trigger("view.toolpaths.hidden");
        view->snapView(V3d_XposYnegZpos, false);
        waitFor(500);
        expect(OcctViewProbe(*view).dumpImage(png), "the view saved");
        trigger("view.toolpaths.all");
        waitFor(200);
    }
    if (chipName) {
        chipName->click();
    }
    waitFor(200);
    expect(highlighted() == 0, "clicked again: no highlight");

    // Two chips: one highlights at a time, each click on the other takes it over.
    probe.modify("Top from the face", [&](doc::Project& p) {
        auto& o = p.setups.front().operations.front();
        o.heights = doc::effectiveHeights(o);
        o.heights.top = {HeightRef::Picked, 0.0, set.shape};
    });
    waitFor(500);
    const auto chipButton = [&](const char* row) {
        return panel->findChild<QToolButton*>(QStringLiteral("heightChipName_") +
                                              QString::fromLatin1(row));
    };
    const auto clickChip = [&](const char* row) {
        if (QToolButton* b = chipButton(row)) {
            b->click();
        }
        waitFor(200);
    };
    const auto checked = [&](const char* row) {
        QToolButton* b = chipButton(row);
        return b && b->isChecked();
    };
    expect(chipButton("top") && chipButton("bottom"), "two chips");
    clickChip("bottom");
    clickChip("top");
    expect(checked("top") && !checked("bottom") && highlighted() == 1,
           "the second chip clicked: it alone highlights");
    clickChip("bottom");
    expect(checked("bottom") && !checked("top") && highlighted() == 1,
           "the first again: it alone highlights");
    clickChip("bottom");
    expect(!checked("bottom") && !checked("top") && highlighted() == 0, "clicked again: none");
    probe.undo(); // the Top as it was
    waitFor(500);
    expect(doc::effectiveHeights(op()).top.from != HeightRef::Picked, "the Top as it was");

    // ×: back to the default reference, the offset kept, in one undo step.
    const double offsetBefore = 1.25;
    probe.modify("Bottom offset", [&](doc::Project& p) {
        p.setups.front().operations.front().heights.bottom.offset = offsetBefore;
    });
    waitFor(500);
    auto* clear = panel->findChild<QToolButton*>(QStringLiteral("heightChipClear_bottom"));
    expect(clear != nullptr, "the chip has a ×");
    clickChip("bottom"); // highlighted while it is cleared
    expect(highlighted() == 1, "highlighted before ×");
    if (clear) {
        clear->click();
    }
    expect(highlighted() == 0, "×: the highlight goes at once");
    waitFor(500);
    const doc::HeightSetting cleared = doc::effectiveHeights(op()).bottom;
    const doc::HeightSetting def = doc::defaultHeights(op()).bottom;
    expect(cleared.from == def.from && !cleared.shape && cleared.offset == offsetBefore,
           "×: the default reference, the offset kept");
    expect(!panel->findChild<QFrame*>(QStringLiteral("heightChip_bottom")), "×: no chip");
    expect(highlighted() == 0, "×: no highlight");
    probe.undo();
    waitFor(500);
    const doc::HeightSetting undone = doc::effectiveHeights(op()).bottom;
    expect(undone.from == HeightRef::Picked && undone.shape && set.shape &&
               undone.shape->sameShape(*set.shape) && undone.offset == offsetBefore,
           "one undo puts the pick back");

    // A face the model no longer has: the chip says so.
    probe.modify("Lose the face", [&](doc::Project& p) {
        auto& s = p.setups.front().operations.front().heights.bottom.shape;
        if (s) {
            s->signature.centroid += ocam::Vec3(1000.0, 1000.0, 1000.0);
            s->signature.measure = 123456.0;
            s->index = 100000;
        }
    });
    waitFor(500);
    chipName = panel->findChild<QToolButton*>(QStringLiteral("heightChipName_bottom"));
    expect(chipName && chipName->text().contains(QStringLiteral("missing")) &&
               chipName->styleSheet().contains(QStringLiteral("#c0392b")),
           "a missing face: the chip says so in the error colour");
    if (chipName) {
        std::printf("chip: %s\n", chipName->text().toUtf8().constData());
    }

    // Another item selected: no planes, no highlight.
    probe.selectFirstSetup();
    waitFor(500);
    expect(planes().empty() && highlighted() == 0, "the setup selected: no planes");
    return failed == 0 ? 0 : 6;
}

/// The heights of a lathe's spindle drilling (#195), on the bored project's Drill (operation 1,
/// after a facing pass): its Feed, Hole top and Bottom are rings on the spindle's axis at the
/// heights its generated cycles have (where generation found the hole from the stock ahead),
/// not guessed from the part: the blind bore's bottom, not the part's back; and with the facing
/// pass off, the stock's front ahead of the part's. The exit code of the test.
int heightSpindleTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto& setups = probe.document()->project().setups;
    if (setups.empty() || setups.front().operations.size() < 2 ||
        setups.front().operations[1].type != "drill") {
        std::fprintf(stderr, "the bored project's second operation is a drill\n");
        return 2;
    }
    const doc::Setup& setup = setups.front();
    const ocam::Uuid drillId = setup.operations[1].id;
    const ocam::Uuid faceId = setup.operations[0].id;
    probe.selectOperation(1);
    // The rings against the cycle its toolpath has now: the exit code of a missing toolpath, or 0.
    const auto check = [&](const std::string& when, ocam::toolpath::DrillCycle* seen) -> int {
        QElapsedTimer t;
        t.start();
        waitFor(300);
        while ((!probe.toolpath(drillId) || probe.toolpathsBusy()) && t.elapsed() < 120000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
        const auto path = probe.toolpath(drillId);
        if (!path || path->cycles.empty()) {
            std::fprintf(stderr, "%s: the drill has no toolpath with a cycle\n", when.c_str());
            return 2;
        }
        if (!showOperationTab(window, QStringLiteral("heights"))) {
            std::fprintf(stderr, "no Heights tab\n");
            return 2;
        }
        waitFor(500);
        const ocam::toolpath::DrillCycle& cycle = path->cycles.front();
        *seen = cycle;
        std::printf("%s: cycle top %.3f, R %.3f, bottom %.3f\n", when.c_str(), cycle.topZ,
                    cycle.retractZ, cycle.bottomZ);
        const doc::Setup& now = probe.document()->project().setups.front();
        const ocam::Transform3 toWcs =
            doc::operationSetup(now, now.operations[1]).wcs.toParent().inverse();
        const std::vector<ocam::view::HeightPlane> shown = OcctViewProbe(*view).heightPlanes();
        const auto find = [&](const char* prefix) -> const ocam::view::HeightPlane* {
            for (const auto& p : shown) {
                if (p.label.rfind(prefix, 0) == 0) {
                    return &p;
                }
            }
            return nullptr;
        };
        // A ring at `z` about the spindle's axis: every point at that height, centred on X0 Y0.
        const auto ringAt = [&](const ocam::view::HeightPlane* p, double z) {
            if (!p || p->outlines.size() != 1 || p->outlines.front().empty()) {
                return false;
            }
            ocam::Vec3 centre = ocam::Vec3::Zero();
            for (const ocam::Vec3& v : p->outlines.front()) {
                const ocam::Vec3 w = toWcs * v;
                if (std::abs(w.z() - z) > 1e-6) {
                    return false;
                }
                centre += w;
            }
            centre /= static_cast<double>(p->outlines.front().size());
            return centre.head<2>().norm() < 1e-6;
        };
        for (const auto& p : shown) {
            std::printf("  %s\n", p.label.c_str());
        }
        expect(ringAt(find("Feed"), cycle.retractZ),
               when + ": the Feed ring at the cycle's R plane");
        expect(ringAt(find("Hole top"), cycle.topZ),
               when + ": the Hole top ring at the cycle's top");
        expect(ringAt(find("Bottom"), cycle.bottomZ),
               when + ": the Bottom ring at the cycle's bottom");
        return 0;
    };

    // Faced first: the hole starts at the part's front (Z0); the drill stops at the blind bore's
    // bottom, 35 mm in, not at the part's back (60 mm).
    ocam::toolpath::DrillCycle faced;
    if (const int code = check("faced", &faced); code != 0) {
        return code;
    }
    expect(std::abs(faced.topZ) < 1e-6, "faced: the hole's top at the part's front");
    expect(std::abs(faced.bottomZ + 35.0) < 1e-3 && faced.bottomZ > -60.0 + 1e-3,
           "faced: the Bottom at the blind bore's bottom, not the part's back");

    // Not faced: stock ahead of the part's front; the hole starts at the stock's front.
    probe.modify("Face off", [&](doc::Project& p) {
        if (doc::Operation* o = p.findOperation(faceId)) {
            o->enabled = false;
        }
    });
    ocam::toolpath::DrillCycle ahead;
    if (const int code = check("stock ahead", &ahead); code != 0) {
        return code;
    }
    expect(ahead.topZ > faced.topZ + 1e-3, "stock ahead: the hole's top at the stock's front");
    expect(std::abs(ahead.bottomZ - faced.bottomZ) < 1e-3,
           "stock ahead: the Bottom still at the bore's bottom");
    probe.undo();
    return failed == 0 ? 0 : 6;
}

/// The heights of milling hole operations measured from WCS zero (#195), on the holes project's
/// Drill (operation 0) and Tap (operation 1) with the plate's through hole and blind hole
/// selected: a Feed height below the holes' tops and a Bottom between the two holes' bottoms are
/// rings at each hole where generation puts them: the Feed (R plane) at least each hole's top; the
/// Bottom as set for the drill, no deeper than each hole's bottom for the tap. The exit code of the
/// test.
int heightHolesTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using doc::HeightRef;
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto& setups = probe.document()->project().setups;
    if (setups.empty() || setups.front().operations.size() < 2 ||
        setups.front().operations[0].type != "drill" ||
        setups.front().operations[1].type != "tap") {
        std::fprintf(stderr, "the holes project's first operations are a drill and a tap\n");
        return 2;
    }
    const ocam::Uuid modelId = probe.document()->project().models.front().id;
    const ocam::cad::Model* model = probe.document()->model(modelId);
    if (!model) {
        std::fprintf(stderr, "no model\n");
        return 2;
    }
    // The through hole and the blind one with a flat bottom: one of each.
    std::vector<doc::ShapeRef> picked;
    for (const ocam::cad::HoleBottom kind :
         {ocam::cad::HoleBottom::Through, ocam::cad::HoleBottom::Flat}) {
        for (const ocam::cad::Hole& h : ocam::cad::findHoles(*model)) {
            if (h.bottom == kind && !h.faces.empty()) {
                const int face = h.faces.front();
                picked.push_back(
                    {modelId, ocam::cad::SubShapeType::Face, face,
                     ocam::cad::signatureOf(*model, ocam::cad::SubShapeType::Face, face)});
                break;
            }
        }
    }
    if (picked.size() < 2) {
        std::fprintf(stderr, "the plate has no through and blind holes\n");
        return 2;
    }
    for (int index : {0, 1}) {
        const char* name = index == 0 ? "drill" : "tap";
        const ocam::Uuid id = setups.front().operations[static_cast<std::size_t>(index)].id;
        probe.modify("Select the holes", [&](doc::Project& p) {
            if (doc::Operation* o = p.findOperation(id)) {
                o->geometry = picked;
            }
        });
        const doc::Setup& setup = probe.document()->project().setups.front();
        const doc::Operation& op = setup.operations[static_cast<std::size_t>(index)];
        const doc::HeightsArea where = doc::heightsArea(*probe.document(), setup, op);
        if (where.holes.size() != 2) {
            std::fprintf(stderr, "%s: %zu holes, want 2\n", name, where.holes.size());
            return 2;
        }
        double lowestTop = where.holes.front().top;
        double deep = where.holes.front().bottom;
        double shallow = deep;
        for (const auto& h : where.holes) {
            lowestTop = std::min(lowestTop, h.top);
            deep = std::min(deep, h.bottom);
            shallow = std::max(shallow, h.bottom);
        }
        const double feed = lowestTop - 3.0;          // below every hole's top
        const double bottom = 0.5 * (deep + shallow); // below the blind hole's bottom
        probe.modify("Heights from WCS zero", [&](doc::Project& p) {
            if (doc::Operation* o = p.findOperation(id)) {
                o->heights = doc::effectiveHeights(*o);
                o->heights.feed = {HeightRef::Origin, feed, std::nullopt};
                o->heights.bottom = {HeightRef::Origin, bottom, std::nullopt};
            }
        });
        probe.selectOperation(index);
        waitFor(500);
        if (!showOperationTab(window, QStringLiteral("heights"))) {
            std::fprintf(stderr, "no Heights tab\n");
            return 2;
        }
        waitFor(500);
        const doc::Setup& now = probe.document()->project().setups.front();
        const ocam::Transform3 toWcs =
            doc::operationSetup(now, now.operations[static_cast<std::size_t>(index)])
                .wcs.toParent()
                .inverse();
        const std::vector<ocam::view::HeightPlane> shown = OcctViewProbe(*view).heightPlanes();
        const auto find = [&](const char* prefix) -> const ocam::view::HeightPlane* {
            for (const auto& p : shown) {
                if (p.label.rfind(prefix, 0) == 0) {
                    return &p;
                }
            }
            return nullptr;
        };
        for (const auto& p : shown) {
            std::printf("  %s: %zu outline(s)\n", p.label.c_str(), p.outlines.size());
        }
        // Each hole's ring at `z(hole)`: one ring per hole, flat, centred on it.
        const auto ringsAt = [&](const ocam::view::HeightPlane* p, auto z) {
            if (!p || p->outlines.size() != where.holes.size()) {
                return false;
            }
            for (const auto& ring : p->outlines) {
                if (ring.empty()) {
                    return false;
                }
                ocam::Vec3 centre = ocam::Vec3::Zero();
                for (const ocam::Vec3& v : ring) {
                    centre += toWcs * v;
                }
                centre /= static_cast<double>(ring.size());
                const auto hole =
                    std::find_if(where.holes.begin(), where.holes.end(), [&](const auto& h) {
                        return (h.position - centre.head<2>()).norm() < 1e-6;
                    });
                if (hole == where.holes.end()) {
                    return false;
                }
                for (const ocam::Vec3& v : ring) {
                    if (std::abs((toWcs * v).z() - z(*hole)) > 1e-6) {
                        return false;
                    }
                }
            }
            return true;
        };
        const std::string what = name;
        expect(ringsAt(find("Feed"), [&](const auto& h) { return std::max(feed, h.top); }),
               what + ": the Feed (R plane) rings at each hole's top, above the Feed height");
        const bool stops = index == 1;
        expect(ringsAt(find("Bottom"),
                       [&](const auto& h) { return stops ? std::max(bottom, h.bottom) : bottom; }),
               what + (stops ? ": the Bottom rings no deeper than each hole's bottom"
                             : ": the Bottom rings at the Bottom height, past the blind hole"));
    }
    return failed == 0 ? 0 : 6;
}

/// The in-process stock while a pick waits (#150), on the dome project's 3D roughing (operation
/// 0) with View > In-Process Stock on: a height pick started from the Bottom row's Pick button
/// or its "Picked face / edge…" option hides the stock for as long as it waits; Esc, a face
/// picked in the view or another operation selected shows it again; a prompt that is only a
/// message (an error, no pick waiting) leaves it shown. The exit code of the test.
int pickHidesStockTest(ocam::gui::MainWindow& window) {
    namespace doc = ocam::document;
    using doc::HeightRef;
    MainWindowProbe probe(window);
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    auto* sim = window.findChild<ocam::gui::SimulationPanel*>();
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    // Shown: in the view. Held off: the panel suppresses it, as it must while a pick waits.
    const auto stockShown = [&] {
        return OcctViewProbe(*view).simulationShown();
    };
    const auto heldOff = [&] {
        return SimulationPanelProbe(*sim).suppressed();
    };
    // Until the stock is shown (it may be simulated first), or `ms` pass.
    const auto waitShown = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (!stockShown() && t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        return stockShown();
    };
    if (!panel || !sim || probe.document()->project().setups.front().operations.size() < 2) {
        std::fprintf(stderr, "the dome project has two operations\n");
        return 2;
    }
    window.commands().find(QStringLiteral("view.inProcessStock"))->action->setChecked(true);
    probe.selectOperation(0);
    if (!waitShown(240000)) {
        std::fprintf(stderr, "the in-process stock of operation 0 is not shown\n");
        return 2;
    }
    waitFor(300);
    const auto bottom = [&] {
        return PropertyPanelProbe(*panel).heightFrom(QStringLiteral("bottom"));
    };
    const auto choose = [&] {
        if (QComboBox* list = bottom()) {
            list->setCurrentIndex(list->findData(static_cast<int>(HeightRef::Picked)));
        }
    };
    const auto pickButton = [&] {
        return PropertyPanelProbe(*panel).heightPick(QStringLiteral("bottom"));
    };
    QAction* escape = nullptr;
    for (QAction* a : window.actions()) {
        if (a->shortcut() == QKeySequence(Qt::Key_Escape)) {
            escape = a;
        }
    }
    if (!escape) {
        std::fprintf(stderr, "no Esc action\n");
        return 2;
    }
    view->selectShapes({}); // nothing selected: a pick waits
    waitFor(200);

    // The Pick button: hidden while it waits (the page rebuilt and all), Esc shows it again.
    QToolButton* pick = pickButton();
    expect(pick != nullptr, "the Bottom row has a Pick button");
    if (pick) {
        pick->click();
    }
    expect(!stockShown() && heldOff() && panel->picking(),
           "Pick button: the stock is hidden at once");
    waitFor(1500);
    expect(PropertyPanelProbe(*panel).pendingPick() == QStringLiteral("height4"),
           "Pick button: a pick waits");
    expect(!stockShown() && heldOff(), "Pick button: still hidden while the pick waits");
    escape->trigger();
    expect(!heldOff() && !panel->picking(), "Esc: no pick waits, the stock is not held off");
    expect(waitShown(10000), "Esc: the stock is shown again");

    // The list's option: hidden while it waits; a face picked in the view shows it again.
    choose();
    waitFor(1500);
    expect(PropertyPanelProbe(*panel).pendingPick() == QStringLiteral("height4"),
           "Picked face / edge…: a pick waits");
    expect(!stockShown() && heldOff(), "Picked face / edge…: hidden while the pick waits");
    view->snapView(V3d_Zpos, false);
    const QString picked = OcctViewProbe(*view).pickAt(domeFacePoint(*view));
    emit view->selectionChanged(picked); // as a click in the view does
    std::printf("picked: %s\n", picked.toUtf8().constData());
    expect(waitShown(240000), "picked: the stock is shown again");
    expect(PropertyPanelProbe(*panel).pendingPick().isEmpty(), "picked: no pick waits");
    expect(doc::effectiveHeights(probe.document()->project().setups.front().operations.front())
                   .bottom.from == HeightRef::Picked,
           "picked: the height is measured from the face");

    // Another operation selected while a pick waits: the pick ends, its stock is shown.
    view->selectShapes({});
    waitFor(200);
    if ((pick = pickButton())) {
        pick->click();
    }
    waitFor(500);
    expect(!PropertyPanelProbe(*panel).pendingPick().isEmpty() && !stockShown(),
           "picking again: hidden");
    probe.selectOperation(1);
    expect(waitShown(240000), "another operation selected: the stock is shown again");
    expect(PropertyPanelProbe(*panel).pendingPick().isEmpty(),
           "another operation selected: no pick waits");

    // A message with no pick waiting (an error): the stock stays.
    emit panel->pickPrompt(QStringLiteral("Something went wrong"));
    waitFor(500);
    expect(stockShown() && !heldOff(), "an error with no pick waiting: the stock stays shown");
    return failed == 0 ? 0 : 6;
}

/// The toolpaths while a pick waits (#196), on the sample project's Pocket (operation 1) with
/// View > Toolpaths on "Selected Operation Only": its toolpath is drawn; the Geometry tab's Select
/// and the Bottom height's Pick hide every toolpath for as long as the pick waits; Done, Esc and
/// a face picked in the view draw it again, and the mode is still the one chosen. The exit code
/// of the test.
int pickHidesToolpathsTest(ocam::gui::MainWindow& window) {
    MainWindowProbe probe(window);
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto drawn = [&] {
        return OcctViewProbe(*view).toolpathsDrawn();
    };
    // Until the selected operation's toolpath is drawn (it may be generated first), or `ms` pass.
    const auto waitDrawn = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (drawn() != 1 && t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        return drawn() == 1;
    };
    const ocam::gui::Command* selectedMode =
        window.commands().find(QStringLiteral("view.toolpaths.selected"));
    QAction* escape = nullptr;
    for (QAction* a : window.actions()) {
        if (a->shortcut() == QKeySequence(Qt::Key_Escape)) {
            escape = a;
        }
    }
    if (!panel || !selectedMode || !escape ||
        probe.document()->project().setups.front().operations.size() < 2) {
        std::fprintf(stderr, "needs the sample project, view.toolpaths.selected and Esc\n");
        return 2;
    }
    selectedMode->action->trigger();
    probe.selectOperation(1);
    if (!waitDrawn(240000)) {
        std::fprintf(stderr, "the toolpath of operation 1 is not drawn (%d drawn)\n", drawn());
        return 2;
    }
    const auto sameMode = [&] {
        return selectedMode->action->isChecked() && drawn() == 1;
    };
    view->selectShapes({}); // nothing selected: a pick waits
    waitFor(200);

    // The Geometry tab's Select (Done while picking): hidden while it waits; Done, Esc show it.
    const auto selectButton = [&]() -> QPushButton* {
        showOperationTab(window, QStringLiteral("geometry"));
        auto* row = panel->findChild<QWidget*>(QStringLiteral("geometryButtons"));
        QList<QPushButton*> buttons =
            row ? row->findChildren<QPushButton*>() : QList<QPushButton*>{};
        std::sort(buttons.begin(), buttons.end(),
                  [](const QPushButton* a, const QPushButton* b) { return a->x() < b->x(); });
        return buttons.isEmpty() ? nullptr : buttons.front();
    };
    QPushButton* select = selectButton();
    expect(select != nullptr, "the Geometry tab has Select");
    if (select) {
        select->click();
        waitFor(300);
        expect(panel->picking() && drawn() == 0, "Select: no toolpath drawn while it waits");
        if ((select = selectButton())) {
            select->click(); // Done
        }
        waitFor(300);
        expect(!panel->picking() && sameMode(), "Done: the toolpath is drawn again");
    }
    if ((select = selectButton())) {
        select->click();
        waitFor(300);
        expect(panel->picking() && drawn() == 0, "Select again: no toolpath drawn");
        escape->trigger();
        waitFor(300);
        expect(!panel->picking() && sameMode(), "Esc: the toolpath is drawn again");
    }

    // The Bottom height's Pick: hidden while it waits; Esc, then a picked face, show it again.
    showOperationTab(window, QStringLiteral("heights"));
    QToolButton* pick = PropertyPanelProbe(*panel).heightPick(QStringLiteral("bottom"));
    expect(pick != nullptr, "the Bottom row has a Pick button");
    if (pick) {
        pick->click();
        waitFor(500);
        expect(panel->picking() && drawn() == 0, "height Pick: no toolpath drawn while it waits");
        escape->trigger();
        waitFor(300);
        expect(!panel->picking() && sameMode(), "Esc: the toolpath is drawn again");
    }
    if ((pick = PropertyPanelProbe(*panel).heightPick(QStringLiteral("bottom")))) {
        pick->click();
        waitFor(500);
        expect(panel->picking() && drawn() == 0, "height Pick again: no toolpath drawn");
        view->snapView(V3d_Zpos, false);
        const QString picked = OcctViewProbe(*view).pickAt(view->rect().center());
        emit view->selectionChanged(picked); // as a click in the view does
        std::printf("picked: %s\n", picked.toUtf8().constData());
        // The height changed: the toolpath is generated again before it is drawn.
        expect(!panel->picking() && waitDrawn(240000) && sameMode(),
               "picked: the toolpath is drawn again");
    }
    return failed == 0 ? 0 : 6;
}

/// Every stock while a pick waits (#225), on the sample project's Pocket (operation 1) with
/// View > Show Stock on: with In-Process on, the Geometry tab's Select hides the in-process stock
/// and draws no stock box in its place; Done brings the in-process stock back, still with no box.
/// With In-Process off, the box is drawn before, hidden while Select or a height Pick waits, and
/// drawn again after Done or Esc. With View > Stock Outline While Picking on (off by default),
/// a waiting pick draws the box as its outline only, with In-Process on or off, and Done brings
/// back what was drawn before. A model imported from `step` and made the setup's stock is hidden
/// while a geometry pick waits, with the option on or off. A height pick and aligning it keep it
/// drawn, and a click in the view picks it: the height is measured from its face, and it is
/// aligned with the part. Show Stock stays on throughout. The exit code of the test.
int pickHidesAllStockTest(ocam::gui::MainWindow& window, const QString& step) {
    namespace doc = ocam::document;
    MainWindowProbe probe(window);
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto action = [&](const char* id) -> QAction* {
        const ocam::gui::Command* c = window.commands().find(QString::fromLatin1(id));
        return c ? c->action : nullptr;
    };
    QAction* show = action("view.showStock");
    QAction* inProcess = action("view.inProcessStock");
    QAction* outlineOption = action("view.stockOutlineWhilePicking");
    QAction* escape = nullptr;
    for (QAction* a : window.actions()) {
        if (a->shortcut() == QKeySequence(Qt::Key_Escape)) {
            escape = a;
        }
    }
    const doc::Document& d = *probe.document();
    if (!panel || !show || !inProcess || !outlineOption || !escape || d.project().setups.empty() ||
        d.project().setups.front().operations.size() < 2 ||
        d.project().setups.front().stock.kind != doc::StockKind::Box) {
        std::fprintf(stderr, "needs the stock commands, Esc and the sample project\n");
        return 2;
    }
    const auto simShown = [&] {
        return OcctViewProbe(*view).simulationShown();
    };
    const auto box = [&] {
        return OcctViewProbe(*view).drawsStockOverlay();
    };
    const auto outline = [&] {
        return OcctViewProbe(*view).drawsStockOutline();
    };
    const auto waitShown = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (!simShown() && t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        return simShown();
    };
    const auto selectButton = [&]() -> QPushButton* {
        showOperationTab(window, QStringLiteral("geometry"));
        auto* row = panel->findChild<QWidget*>(QStringLiteral("geometryButtons"));
        QList<QPushButton*> buttons =
            row ? row->findChildren<QPushButton*>() : QList<QPushButton*>{};
        std::sort(buttons.begin(), buttons.end(),
                  [](const QPushButton* a, const QPushButton* b) { return a->x() < b->x(); });
        return buttons.isEmpty() ? nullptr : buttons.front();
    };
    // Select, then Done: `during` while it waits, `after` once Done.
    const auto selectThenDone = [&](const std::function<void()>& during,
                                    const std::function<void()>& after) {
        QPushButton* select = selectButton();
        expect(select != nullptr, "the Geometry tab has Select");
        if (!select) {
            return;
        }
        select->click();
        waitFor(300);
        expect(panel->picking(), "Select: a pick waits");
        during();
        if ((select = selectButton())) {
            select->click(); // Done
        }
        waitFor(300);
        expect(!panel->picking(), "Done: no pick waits");
        after();
    };
    // As the menu does: In-Process acts on triggered, not on toggled.
    const auto setInProcess = [&](bool on) {
        if (inProcess->isChecked() != on) {
            inProcess->trigger();
        }
    };
    show->setChecked(true);
    expect(outlineOption->isCheckable() && !outlineOption->isChecked(),
           "Stock Outline While Picking is off by default");

    // In-Process on: the in-process stock goes while the pick waits, and no box takes its place.
    setInProcess(true);
    probe.selectOperation(1);
    if (!waitShown(240000)) {
        std::fprintf(stderr, "the in-process stock of operation 1 is not shown\n");
        return 2;
    }
    view->selectShapes({}); // nothing selected: a pick waits
    waitFor(300);
    expect(!box(), "In-Process on: no box under the in-process stock");
    selectThenDone(
        [&] {
            expect(!simShown(), "In-Process on, Select: no in-process stock");
            expect(!box(), "In-Process on, Select: no stock box in its place");
        },
        [&] {
            expect(waitShown(240000), "In-Process on, Done: the in-process stock is back");
            expect(!box(), "In-Process on, Done: still no box");
        });
    expect(show->isChecked(), "In-Process on: Show Stock is still on");

    // In-Process off: the box is drawn before, hidden while a pick waits, drawn after.
    setInProcess(false);
    waitFor(500);
    expect(!simShown() && box(), "In-Process off: the box is drawn");
    selectThenDone([&] { expect(!box(), "In-Process off, Select: the box is hidden"); },
                   [&] { expect(box(), "In-Process off, Done: the box is drawn again"); });
    if (QPushButton* select = selectButton()) {
        select->click();
        waitFor(300);
        expect(panel->picking() && !box(), "In-Process off, Select again: the box is hidden");
        escape->trigger();
        waitFor(300);
        expect(!panel->picking() && box(), "In-Process off, Esc: the box is drawn again");
    }
    showOperationTab(window, QStringLiteral("heights"));
    if (QToolButton* pick = PropertyPanelProbe(*panel).heightPick(QStringLiteral("bottom"))) {
        pick->click();
        waitFor(500);
        expect(panel->picking() && !box(), "height Pick: the box is hidden");
        escape->trigger();
        waitFor(300);
        expect(!panel->picking() && box(), "height Pick, Esc: the box is drawn again");
    } else {
        expect(false, "the Bottom row has a Pick button");
    }
    expect(show->isChecked(), "In-Process off: Show Stock is still on");

    // Stock Outline While Picking on: the box's outline only while a pick waits.
    outlineOption->setChecked(true);
    waitFor(200);
    expect(QSettings().value(QStringLiteral("stockOutlineWhilePicking")) == QVariant(true),
           "outline on: remembered in the settings");
    expect(box() && !outline(), "outline on, In-Process off: the box is drawn filled");
    selectThenDone(
        [&] {
            expect(box() && outline(), "outline on, In-Process off, Select: the box's outline");
        },
        [&] {
            expect(box() && !outline(), "outline on, In-Process off, Done: the box filled again");
        });
    setInProcess(true);
    if (!waitShown(240000)) {
        expect(false, "outline on, In-Process on: the in-process stock is shown");
    }
    expect(!box(), "outline on, In-Process on: no box under the in-process stock");
    selectThenDone(
        [&] {
            expect(!simShown(), "outline on, In-Process on, Select: no in-process stock");
            expect(box() && outline(), "outline on, In-Process on, Select: the box's outline");
        },
        [&] {
            expect(waitShown(240000), "outline on, In-Process on, Done: the in-process stock");
            expect(!box(), "outline on, In-Process on, Done: no box");
        });
    setInProcess(false);
    outlineOption->setChecked(false);
    waitFor(500);
    expect(box() && !outline(), "outline off again: the box is drawn filled");
    expect(show->isChecked(), "outline: Show Stock is still on");

    // A stock model: drawn before, hidden while a pick waits, drawn after.
    if (!probe.importInBackground(step)) {
        std::fprintf(stderr, "the import of %s failed\n", step.toUtf8().constData());
        return 2;
    }
    const ocam::Uuid stockId = d.project().models.back().id;
    probe.modify("Stock from a model", [&](doc::Project& p) {
        doc::Setup& s = p.setups.front();
        s.stock.kind = doc::StockKind::Model;
        s.stock.model = stockId;
    });
    probe.selectOperation(1);
    waitFor(500);
    view->selectShapes({});
    waitFor(300);
    expect(OcctViewProbe(*view).showsAsStock(stockId), "the model is the setup's stock");
    expect(OcctViewProbe(*view).drawsModel(stockId), "stock model: drawn");
    selectThenDone(
        [&] {
            expect(!OcctViewProbe(*view).drawsModel(stockId), "stock model, Select: hidden");
            expect(!box(), "stock model, Select: no box");
        },
        [&] {
            expect(OcctViewProbe(*view).drawsModel(stockId), "stock model, Done: drawn again");
        });
    outlineOption->setChecked(true);
    waitFor(200);
    selectThenDone(
        [&] {
            expect(!OcctViewProbe(*view).drawsModel(stockId),
                   "stock model, outline on, Select: hidden");
        },
        [&] {
            expect(OcctViewProbe(*view).drawsModel(stockId),
                   "stock model, outline on, Done: drawn again");
        });
    outlineOption->setChecked(false);
    expect(show->isChecked(), "stock model: Show Stock is still on");

    // A height pick may land on a stock model, and an alignment may move one or align with it:
    // they keep the stock models (the box stays hidden), and a click in the view picks them. The
    // stock model is lifted above the part, so from the top its faces are the first hit.
    probe.modify("Lift the stock model", [&](doc::Project& p) {
        for (doc::ModelEntry& m : p.models) {
            if (m.id == stockId) {
                m.placement = doc::Frame{};
                m.placement.origin = ocam::Vec3(0.0, 0.0, 500.0);
            }
        }
    });
    probe.selectOperation(1);
    waitFor(500);
    view->selectShapes({});
    waitFor(300);
    view->snapView(V3d_Zpos, false);
    waitFor(300);
    // Clicks across the view, as a user would, until one picks a face of the stock model; then
    // the click is reported as the view does. False when no click reaches it.
    const auto clickStockModel = [&] {
        const QRect r = view->rect();
        for (int y = 1; y < 16; ++y) {
            for (int x = 1; x < 16; ++x) {
                const QPoint at(r.left() + r.width() * x / 16, r.top() + r.height() * y / 16);
                const QString picked = OcctViewProbe(*view).pickAt(at);
                const auto shapes = view->selectedShapes();
                if (!shapes.empty() && shapes.front().model == stockId &&
                    shapes.front().type == ocam::cad::SubShapeType::Face) {
                    std::printf("picked: %s\n", picked.toUtf8().constData());
                    emit view->selectionChanged(picked); // as a click in the view does
                    return true;
                }
            }
        }
        view->selectShapes({});
        return false;
    };
    const auto opBottom = [&] {
        return doc::effectiveHeights(d.project().setups.front().operations.at(1)).bottom;
    };
    showOperationTab(window, QStringLiteral("heights"));
    if (QToolButton* pick = PropertyPanelProbe(*panel).heightPick(QStringLiteral("bottom"))) {
        pick->click();
        waitFor(500);
        expect(panel->picking() && OcctViewProbe(*view).drawsModel(stockId),
               "stock model, height Pick: drawn");
        expect(!box(), "stock model, height Pick: no box");
        expect(clickStockModel(), "stock model, height Pick: a click picks its face");
        waitFor(500);
        const doc::HeightSetting bottom = opBottom();
        expect(!panel->picking() && bottom.from == doc::HeightRef::Picked && bottom.shape &&
                   bottom.shape->modelId == stockId,
               "stock model, height Pick: the Bottom is measured from its face");
        expect(OcctViewProbe(*view).drawsModel(stockId), "stock model, height picked: drawn");
    } else {
        expect(false, "stock model: the Bottom row has a Pick button");
    }

    // Aligning the stock model: a face of it, then a face of the part; it is placed.
    const doc::Frame lifted = d.project().findModel(stockId)->placement;
    const ocam::Uuid partId = *d.project().setups.front().modelId;
    int partFace = 0;
    if (const ocam::cad::Model* part = d.model(partId)) {
        for (int i = 1; i <= ocam::cad::subShapeCount(*part, ocam::cad::SubShapeType::Face); ++i) {
            if (ocam::cad::subShapeGeometry(*part, ocam::cad::SubShapeType::Face, i).kind ==
                ocam::cad::SubShapeGeometry::Kind::Plane) {
                partFace = i;
                break;
            }
        }
    }
    expect(partFace > 0, "the part has a flat face");
    probe.selectModel(stockId);
    waitFor(300);
    view->selectShapes({});
    PropertyPanelProbe(*panel).startAlignPick(stockId);
    waitFor(300);
    expect(panel->picking() && OcctViewProbe(*view).drawsModel(stockId),
           "stock model, aligning it: drawn");
    expect(clickStockModel(), "stock model, aligning it: a click picks its face");
    waitFor(300);
    expect(panel->picking(), "stock model, aligning it: waits for the face to align it with");
    view->selectShapes({{partId, ocam::cad::SubShapeType::Face, partFace}});
    emit view->selectionChanged(QString()); // as a click in the view does
    waitFor(500);
    expect(!panel->picking(), "stock model, aligned: no pick waits");
    expect(!(d.project().findModel(stockId)->placement == lifted),
           "stock model, aligned: it was placed");
    expect(OcctViewProbe(*view).drawsModel(stockId), "stock model, aligned: drawn");
    std::printf("pick hides all stock test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// View > Show Stock (#163), on the dome project (a box stock): off hides the box; a model
/// imported from `step` and placed above the part as the setup's stock is hidden too, so a height
/// pick from the top lands on the part's face, not on the stock; on shows the stock, and picks
/// hit it, again. The toggle changes nothing in the project, and the setting is remembered. The
/// exit code of the test: 0 when all hold, 6 otherwise.
int showStockTest(ocam::gui::MainWindow& window, const QString& step) {
    namespace doc = ocam::document;
    using doc::HeightRef;
    using ocam::Uuid;
    using ocam::Vec3;
    MainWindowProbe probe(window);
    auto* panel = window.findChild<ocam::gui::PropertyPanel*>();
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const ocam::gui::Command* command = window.commands().find(QStringLiteral("view.showStock"));
    QAction* show = command ? command->action : nullptr;
    const doc::Document& d = *probe.document();
    if (!panel || !show || d.project().setups.empty() || !d.project().setups.front().modelId ||
        d.project().setups.front().stock.kind != doc::StockKind::Box) {
        std::fprintf(stderr, "needs the view.showStock command and the dome project\n");
        return 2;
    }
    const Uuid partId = *d.project().setups.front().modelId;
    const auto remembered = [] {
        return QSettings().value(QStringLiteral("showStock"));
    };
    expect(show->isCheckable() && show->isChecked(), "Show Stock is on by default");
    expect(!show->shortcut().isEmpty(), "Show Stock has a shortcut");

    // The box stock.
    probe.selectOperation(0);
    waitFor(500);
    expect(OcctViewProbe(*view).drawsStockOverlay(), "on: the box stock is drawn");
    const doc::Project before = d.project();
    show->setChecked(false);
    waitFor(200);
    expect(!OcctViewProbe(*view).drawsStockOverlay(), "off: the box stock is hidden");
    expect(d.project() == before, "off: the project is unchanged");
    expect(remembered() == QVariant(false), "off: remembered in the settings");
    probe.selectFirstSetup(); // the view built again: still hidden
    waitFor(300);
    expect(!OcctViewProbe(*view).drawsStockOverlay(), "off: still hidden after a refresh");
    show->setChecked(true);
    waitFor(200);
    expect(OcctViewProbe(*view).drawsStockOverlay(), "on again: the box stock is drawn");
    expect(remembered() == QVariant(true), "on again: remembered in the settings");

    // A stock model above the part: a pick from the top hits it while it shows.
    if (!probe.importInBackground(step)) {
        std::fprintf(stderr, "the import of %s failed\n", step.toUtf8().constData());
        return 2;
    }
    const Uuid stockId = d.project().models.back().id;
    probe.modify("Stock from a model", [&](doc::Project& p) {
        for (doc::ModelEntry& m : p.models) {
            if (m.id == stockId) {
                m.placement.origin = Vec3(-10.0, 10.0, 35.0); // over the dome's top
            }
        }
        doc::Setup& s = p.setups.front();
        s.stock.kind = doc::StockKind::Model;
        s.stock.model = stockId;
    });
    probe.selectOperation(0);
    waitFor(500);
    expect(OcctViewProbe(*view).showsAsStock(stockId), "the model is the setup's stock");
    expect(OcctViewProbe(*view).drawsModel(stockId), "on: the stock model is drawn");
    view->snapView(V3d_Zpos, false);
    waitFor(200);
    // Beside the view's centre: the dome's apex there is a degenerate edge. Over the dome, and
    // under the floor of the stock model's pocket.
    const QPoint at = view->rect().center() + QPoint(15, 10);
    const auto pickedModel = [&]() -> std::optional<Uuid> {
        const QString picked = OcctViewProbe(*view).pickAt(at);
        std::printf("picked: %s\n", picked.toUtf8().constData());
        const auto shapes = view->selectedShapes();
        return shapes.empty() ? std::nullopt : std::optional<Uuid>(shapes.front().model);
    };
    expect(pickedModel() == stockId, "on: a pick from the top hits the stock model");
    view->selectShapes({});
    waitFor(200);

    // Off: hidden, and a height pick lands on the part.
    show->setChecked(false);
    waitFor(200);
    expect(!OcctViewProbe(*view).drawsModel(stockId), "off: the stock model is hidden");
    expect(OcctViewProbe(*view).drawsModel(partId), "off: the part is drawn");
    QComboBox* bottom = PropertyPanelProbe(*panel).heightFrom(QStringLiteral("bottom"));
    expect(bottom != nullptr, "the 3D roughing has a Bottom row");
    if (bottom) {
        bottom->setCurrentIndex(bottom->findData(static_cast<int>(HeightRef::Picked)));
    }
    waitFor(500);
    expect(PropertyPanelProbe(*panel).pendingPick() == QStringLiteral("height4"),
           "off: a height pick waits");
    const QString picked = OcctViewProbe(*view).pickAt(at);
    std::printf("picked: %s\n", picked.toUtf8().constData());
    emit view->selectionChanged(picked); // as a click in the view does
    waitFor(1000);
    const doc::HeightSetting set =
        doc::effectiveHeights(d.project().setups.front().operations.front()).bottom;
    expect(set.from == HeightRef::Picked && set.shape && set.shape->modelId == partId,
           "off: the height pick lands on the part");
    expect(set.shape && set.shape->type == ocam::cad::SubShapeType::Face,
           "off: on the part's face");
    view->selectShapes({});
    waitFor(200);

    // On again: the stock model shows and takes picks.
    show->setChecked(true);
    waitFor(200);
    expect(OcctViewProbe(*view).drawsModel(stockId), "on again: the stock model is drawn");
    expect(pickedModel() == stockId, "on again: a pick from the top hits the stock model");
    view->selectShapes({});
    std::printf("show stock test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

/// The stock toggles (#179), on the dome project: the ribbon's Stock section and the View menu
/// put Show, In-Process and Transparent in that order. Show is the master switch: off, with
/// In-Process on and an operation selected, no stock is drawn, initial or in-process, and
/// In-Process stays checked; on, the in-process stock is drawn; off again, the initial stock does
/// not come back; In-Process off with Show on draws the initial stock. When `prefix` is not
/// empty the window, its 3D view included, is saved as `<prefix>_off.png` (Show off) and
/// `<prefix>_on.png` (Show on).
/// The exit code of the test: 0 when all hold, 6 otherwise.
int stockTogglesTest(ocam::gui::MainWindow& window, const QString& prefix) {
    MainWindowProbe probe(window);
    ocam::gui::OcctView* view = probe.view();
    int failed = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto action = [&](const char* id) -> QAction* {
        const ocam::gui::Command* c = window.commands().find(QString::fromLatin1(id));
        return c ? c->action : nullptr;
    };
    QAction* show = action("view.showStock");
    QAction* inProcess = action("view.inProcessStock");
    QAction* transparent = action("view.transparentStock");
    auto* bar = window.findChild<QToolBar*>(QStringLiteral("mainToolBar"));
    if (!show || !inProcess || !transparent || !bar || probe.document()->project().setups.empty() ||
        probe.document()->project().setups.front().operations.empty()) {
        std::fprintf(stderr, "needs the stock commands, the toolbar and the dome project\n");
        return 2;
    }

    // The order: in the ribbon's Stock row, and in the View menu.
    const auto rowIndex = [&](QAction* a) {
        for (QToolButton* b : bar->findChildren<QToolButton*>()) {
            if (b->defaultAction() != a || !b->parentWidget() || !b->parentWidget()->layout()) {
                continue;
            }
            QLayoutItem* row = b->parentWidget()->layout()->itemAt(0);
            return row && row->layout() ? row->layout()->indexOf(b) : -1;
        }
        return -1;
    };
    const int ribbon[] = {rowIndex(show), rowIndex(inProcess), rowIndex(transparent)};
    std::printf("ribbon: Show %d, In-Process %d, Transparent %d\n", ribbon[0], ribbon[1],
                ribbon[2]);
    expect(ribbon[0] >= 0 && ribbon[0] < ribbon[1] && ribbon[1] < ribbon[2],
           "ribbon: Show, In-Process, Transparent");
    QMenu* viewMenu = nullptr;
    for (QAction* top : window.menuBar()->actions()) {
        if (top->menu() && top->menu()->actions().contains(show)) {
            viewMenu = top->menu();
        }
    }
    const QList<QAction*> items = viewMenu ? viewMenu->actions() : QList<QAction*>();
    const qsizetype menu[] = {items.indexOf(show), items.indexOf(inProcess),
                              items.indexOf(transparent)};
    expect(menu[0] >= 0 && menu[0] < menu[1] && menu[1] < menu[2],
           "View menu: Show, In-Process, Transparent");

    const auto simShown = [&] {
        return OcctViewProbe(*view).simulationShown();
    };
    const auto overlay = [&] {
        return OcctViewProbe(*view).drawsStockOverlay();
    };
    const auto waitShown = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (!simShown() && t.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        return simShown();
    };
    const auto save = [&](const char* suffix) {
        if (!prefix.isEmpty()) {
            expect(grabWithView(window, *view).save(prefix + QString::fromLatin1(suffix)),
                   "window saved");
        }
    };

    // Show off, In-Process on: nothing drawn, and In-Process keeps its state.
    show->setChecked(false);
    inProcess->setChecked(true);
    probe.selectOperation(0);
    waitFor(3000);
    expect(inProcess->isChecked(), "Show off: In-Process stays checked");
    expect(!simShown(), "Show off, In-Process on: no in-process stock");
    expect(!overlay(), "Show off, In-Process on: no initial stock");
    save("_off.png");

    // Show on: the in-process stock after the operation.
    show->setChecked(true);
    expect(waitShown(240000), "Show on: the in-process stock is drawn");
    expect(!overlay(), "Show on: the initial stock is not drawn over it");
    waitFor(500);
    save("_on.png");

    // Show off again: the in-process stock goes, the initial one does not come back.
    show->setChecked(false);
    waitFor(500);
    expect(!simShown() && !overlay(), "Show off again: no stock at all");
    expect(inProcess->isChecked(), "Show off again: In-Process stays checked");

    // In-Process off, Show on: the initial stock.
    inProcess->setChecked(false);
    show->setChecked(true);
    waitFor(500);
    expect(!simShown() && overlay(), "In-Process off, Show on: the initial stock");
    std::printf("stock toggles test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

int lockTest(ocam::gui::MainWindow& window, const QString& copy) {
    using namespace ocam;
    MainWindowProbe probe(window);
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        failed += ok ? 0 : 1;
    };
    const std::filesystem::path from = *probe.document()->path();
    const std::filesystem::path to(copy.toStdU16String());
    std::error_code ec;
    std::filesystem::remove(to, ec);
    std::filesystem::remove(document::lockFilePath(to), ec);
    std::filesystem::copy_file(from, to, ec);
    if (ec) {
        std::fprintf(stderr, "cannot copy the project to %s\n", copy.toUtf8().constData());
        return 2;
    }
    bool loaded = false;
    QEventLoop loop;
    QObject::connect(&window, &gui::MainWindow::loadFinished, &loop, [&](bool ok) {
        loaded = ok;
        loop.quit();
    });
    QTimer::singleShot(60000, &loop, &QEventLoop::quit);
    window.openFile(copy);
    loop.exec();
    check(loaded, "the copy opens");
    check(probe.holdsLock(), "the window holds the copy's lock");
    check(document::projectLockState(to) == document::LockState::Own,
          "the lock file names this process");
    {
        // A second lock of this process counts as held and leaves the file to the window.
        const document::ProjectLock second(to);
        check(second.held(), "this process's own lock counts as held here");
    }
    check(std::filesystem::exists(document::lockFilePath(to)),
          "the lock stays while the window has the project open");
    probe.newDocument();
    check(!probe.holdsLock(), "a new document holds no lock");
    check(!std::filesystem::exists(document::lockFilePath(to)), "the lock file is given back");
    std::filesystem::remove(to, ec);
    return failed == 0 ? 0 : 15;
}

/// The workholding editor's page for a kind (DL-0035; --workholding-editor-test), on a dovetail
/// fixture with a locating pin: a template without a kind asks for one; the dovetail's sections
/// and datum rows; the flanks, the seat and the pin picked on the model; the tenon and slot
/// that follow. Saves the dialog. The exit code of the test: 0 when all hold, 17 otherwise.
int workholdingEditorTest(QApplication& app, const QString& step, const QString& shot) {
    using namespace ocam;
    using T = cad::SubShapeType;
    using G = cad::SubShapeGeometry;
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        failed += ok ? 0 : 1;
    };
    CancelToken cancel;
    NullProgress progress;
    std::vector<document::SolidPart> parts;
    std::vector<std::string> names;
    std::vector<cad::Model> models;
    for (auto& body :
         cad::importStepAssembly(std::filesystem::path(step.toStdU16String()), cancel, progress)) {
        names.push_back(body.name);
        models.push_back(body.model);
        parts.push_back({body.name, body.model, body.colour});
    }
    if (names.size() != 4) {
        std::fprintf(stderr, "expected a base, two jaws and a pin\n");
        return 3;
    }
    gui::WorkholdingLibraryDialog dialog;
    dialog.show();
    WorkholdingLibraryDialogProbe probe(dialog);
    probe.newFromParts("Pinned dovetail", std::move(parts));
    // The first face of a part, as the editor reads it from its file, that `wanted` holds for.
    const auto face = [&](std::size_t i, const auto& wanted) {
        const document::WorkholdingPackage pkg = dialog.editedPackage();
        const cad::Model m = cad::Model::importStepData(
            pkg.files.at(pkg.workholding.parts[i].sha256), names[i], cancel, progress);
        for (int f = 1; f <= cad::subShapeCount(m, T::Face); ++f) {
            if (wanted(cad::subShapeGeometry(m, T::Face, f))) {
                return f;
            }
        }
        return 0;
    };
    const auto flat = [](const Vec3& n) {
        return [n](const G& g) {
            return g.kind == G::Kind::Plane && g.direction.isApprox(n, 1e-6);
        };
    };
    const auto leaning = [](double towards) {
        return [towards](const G& g) {
            return g.kind == G::Kind::Plane && g.direction.y() * towards > 0.5 &&
                   g.direction.z() < -0.1;
        };
    };
    const auto round = [](const G& g) {
        return g.kind == G::Kind::Cylinder;
    };
    const QStringList dovetailSections{QStringLiteral("What holds the stock"),
                                       QStringLiteral("Tenon"), QStringLiteral("Locating pins"),
                                       QStringLiteral("On the machine")};

    check(!dialog.editedPackage().workholding.type &&
              probe.typeNote().contains(QStringLiteral("Choose what kind")) &&
              probe.shownSections().isEmpty(),
          "without a kind, the editor asks for one and shows no settings");
    probe.setType(document::FixtureType::Vise);
    check(probe.shownSections() == QStringList{QStringLiteral("What holds the stock"),
                                               QStringLiteral("Opening"),
                                               QStringLiteral("On the machine")} &&
              probe.roleLabels() == QStringList{QStringLiteral("Fixed jaw face"),
                                                QStringLiteral("Moving jaw face"),
                                                QStringLiteral("Jaw tops"), QStringLiteral("Bed")},
          "a vise has its jaw faces, the jaw tops, the bed and an opening");
    probe.setType(document::FixtureType::Dovetail);
    check(probe.typeNote().isEmpty() && probe.shownSections() == dovetailSections &&
              probe.roleLabels() == QStringList{QStringLiteral("Flank A"),
                                                QStringLiteral("Flank B"), QStringLiteral("Seat"),
                                                QStringLiteral("Centre")},
          "a dovetail has its flanks, the seat, its centre, the tenon and the pins");
    check(probe.pickRole(QStringLiteral("Flank A"), names[3], T::Face, face(3, round))
              .contains(QStringLiteral("flat face")),
          "a round face is refused as a flank");
    check(probe.pickRole(QStringLiteral("Flank A"), names[1], T::Face, face(1, leaning(1.0)))
              .contains(QStringLiteral("picked")),
          "flank A is picked on the model");
    check(probe.pickRole(QStringLiteral("Flank B"), names[2], T::Face, face(2, leaning(-1.0)))
              .contains(QStringLiteral("picked")),
          "flank B");
    check(probe.pickRole(QStringLiteral("Seat"), names[1], T::Face, face(1, flat(Vec3::UnitZ())))
              .contains(QStringLiteral("picked")),
          "the seat");
    check(probe.asReadText().contains(QStringLiteral("60.00")) &&
              probe.asReadText().contains(QStringLiteral("6.000")),
          "the flank angles and the floor are read from the model");
    check(probe.resultText().contains(QStringLiteral("30.000 mm wide and 5.500 mm deep")),
          "what the stock is cut to is shown");
    // The flank picked again is the same datum, not another.
    probe.pickRole(QStringLiteral("Flank A"), names[1], T::Face, face(1, leaning(1.0)));
    check(dialog.editedPackage().workholding.datums.size() == 3,
          "a datum picked again is replaced");
    const int pin = face(3, round);
    check(probe.pickPin(names[0], T::Face, face(0, flat(Vec3::UnitZ())))
              .contains(QStringLiteral("round side")),
          "a flat face is refused as a pin");
    check(probe.pickPin(names[3], T::Face, pin).contains(QStringLiteral("flank B")),
          "the pin is picked: its slot opens to flank B's side");
    check(probe.pickPin(names[3], T::Face, pin).contains(QStringLiteral("already")),
          "the same pin again adds nothing");
    auto* pins = dialog.findChild<QTableWidget*>(QStringLiteral("workholdingPins"));
    check(pins && pins->rowCount() == 1 && pins->item(0, 2) &&
              pins->item(0, 2)->text().contains(QStringLiteral("Flank B")),
          "the pin is in the pins table");
    {
        const document::WorkholdingTemplate w = dialog.editedPackage().workholding;
        const bool one = w.holdings.size() == 1 && w.holdings.front().slotOffsets.size() == 1;
        check(w.type == document::FixtureType::Dovetail && one, "a dovetail with one slot");
        if (one) {
            const document::StockHolding& h = w.holdings.front();
            check(h.kind == document::HoldingKind::Dovetail && h.faceA == "Flank A" &&
                      h.faceB == "Flank B" && h.seat == "Seat",
                  "the holding has the datums picked");
            check(std::abs(std::abs(h.slotOffsets[0]) - 25.0) < 1e-6 &&
                      std::abs(h.slotAcross[0] - 10.0) < 1e-6,
                  "the slot is where the pin is");
            check(std::abs(h.slotWidth - 6.0) < 1e-9, "as wide as the pin");
        }
        check(w.validate().empty() && probe.issuesText().isEmpty(), "nothing is wrong with it");
    }
    if (auto* depth = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("workholdingTenonDepth"))) {
        depth->setValue(3.0);
        check(dialog.editedPackage().workholding.holdings.front().depth == 3.0 &&
                  probe.resultText().contains(QStringLiteral("3.000 mm deep")),
              "a typed tenon depth is the holding's");
        depth->setValue(0.0);
        check(probe.resultText().contains(QStringLiteral("5.500 mm deep")),
              "and 0 is down to the floor again");
    } else {
        check(false, "the tenon depth is on the page");
    }
    if (pins && pins->rowCount() == 1) {
        pins->item(0, 0)->setText(QStringLiteral("-20"));
        const document::WorkholdingTemplate w = dialog.editedPackage().workholding;
        check(w.holdings.front().slotOffsets == std::vector<double>{-20.0} &&
                  w.holdings.front().slotAcross == std::vector<double>{10.0},
              "a position typed in the pins table is the holding's");
    }
    int code = 0;
    QTimer::singleShot(500, &app, [&] {
        check(probe.snapshot().save(shot), "the editor's screenshot is saved");
        std::printf("workholding editor test: %s\n", failed == 0 ? "all ok" : "FAILED");
        code = failed == 0 ? 0 : 17;
        QApplication::exit(code);
    });
    QApplication::exec();
    return code;
}

/// The wizard's dovetail questions on a fixture with a locating pin (DL-0113;
/// --wizard-dovetail-test): a wrong click taken back with Clear, the flanks and the seat, the
/// pin clicked, taken out and clicked again; the template has the pin's slot. Saves the
/// wizard's last page. The exit code of the test: 0 when all hold, 17 otherwise.
int wizardDovetailTest(QApplication& app, const QString& step, const QString& shot) {
    using namespace ocam;
    using T = cad::SubShapeType;
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        failed += ok ? 0 : 1;
    };
    CancelToken cancel;
    NullProgress progress;
    document::WorkholdingPackage start;
    start.workholding.name = "Pinned dovetail";
    std::map<std::string, cad::Model> models;
    std::vector<std::string> names;
    for (auto& body :
         cad::importStepAssembly(std::filesystem::path(step.toStdU16String()), cancel, progress)) {
        const document::WorkholdingPart part =
            document::addWorkholdingPart(start, body.name, body.model);
        models.emplace(part.sha256, cad::Model::importStepData(start.files.at(part.sha256),
                                                               body.name, cancel, progress));
        names.push_back(body.name);
    }
    if (names.size() != 4) {
        std::fprintf(stderr, "expected a base, two jaws and a pin\n");
        return 3;
    }
    gui::WorkholdingWizard wizard(start, models);
    wizard.show();
    WorkholdingWizardProbe probe(wizard);
    // The first face of a part whose geometry satisfies `wanted`.
    const auto face = [&](std::size_t i, const auto& wanted) {
        const cad::Model& m = *probe.partModel(names[i]);
        for (int f = 1; f <= cad::subShapeCount(m, T::Face); ++f) {
            if (wanted(cad::subShapeGeometry(m, T::Face, f))) {
                return f;
            }
        }
        return 0;
    };
    using G = cad::SubShapeGeometry;
    const auto flat = [](const Vec3& n) {
        return [n](const G& g) {
            return g.kind == G::Kind::Plane && g.direction.isApprox(n, 1e-6);
        };
    };
    const auto leaning = [](double towards) {
        return [towards](const G& g) {
            return g.kind == G::Kind::Plane && g.direction.y() * towards > 0.5 &&
                   g.direction.z() < -0.1;
        };
    };
    const auto round = [](const G& g) {
        return g.kind == G::Kind::Cylinder;
    };
    auto* clear = wizard.findChild<QPushButton*>(QStringLiteral("wizardClearAnswer"));
    check(clear != nullptr, "the wizard has a Clear button");
    if (!clear) {
        return 17;
    }
    wizard.setType(document::FixtureType::Dovetail);
    check(wizard.next(), "the kind is chosen");
    check(!clear->isVisible(), "nothing to clear before a click");
    // The wrong face for the first flank, taken back.
    check(probe.clickShape(names[1], T::Face, face(1, flat(Vec3::UnitZ()))) && clear->isVisible(),
          "a face is clicked for the first flank");
    clear->click();
    check(!clear->isVisible() && !wizard.next(), "Clear takes the answer back: it is asked again");
    check(probe.clickShape(names[1], T::Face, face(1, leaning(1.0))) && wizard.next(),
          "the first flank");
    check(probe.clickShape(names[2], T::Face, face(2, leaning(-1.0))) && wizard.next(),
          "the second flank");
    check(probe.clickShape(names[1], T::Face, face(1, flat(Vec3::UnitZ()))) && wizard.next(),
          "the seat");
    check(probe.stepTitle().contains(QStringLiteral("locating pin")), "the pins are asked for");
    // A flat face is no pin; the pin's round side is, and a second click takes it out.
    check(!probe.clickShape(names[0], T::Face, face(0, flat(Vec3::UnitZ()))) &&
              probe.problemText().contains(QStringLiteral("round side")),
          "a flat face is refused as a pin");
    const int pin = face(3, round);
    check(probe.clickShape(names[3], T::Face, pin), "the pin is clicked");
    check(!probe.clickShape(names[3], T::Face, pin), "clicked again, it is taken out");
    check(probe.clickShape(names[3], T::Face, pin) && wizard.next(), "and clicked again");
    // The fixture's centre (DL-0127): skipped, it has none.
    check(probe.stepTitle().contains(QStringLiteral("centre")),
          "the fixture's centre is asked for");
    check(wizard.next(), "the centre: skipped");
    check(wizard.next(), "what it stands on: skipped");
    // The flank that locates, on the last page.
    auto* fixed = wizard.findChild<QComboBox*>(QStringLiteral("wizardFixedFlank"));
    check(fixed && fixed->isVisible() &&
              fixed->currentData().toInt() == static_cast<int>(document::FixedFlank::None),
          "the last page asks which flank is fixed: self-centring at first");
    if (fixed) {
        fixed->setCurrentIndex(fixed->findData(static_cast<int>(document::FixedFlank::FlankA)));
    }
    int code = 0;
    QTimer::singleShot(500, &app, [&] {
        check(probe.snapshot().save(shot), "the wizard's screenshot is saved");
        check(wizard.finish(), "Finish");
        const document::WorkholdingTemplate& w = wizard.result().workholding;
        check(!w.holdings.empty() &&
                  w.holdings.front().fixedFlank == document::FixedFlank::FlankA &&
                  w.holdings.front().centre.empty(),
              "flank A is the fixed flank; no centre");
        const bool one = !w.holdings.empty() && w.holdings.front().slotOffsets.size() == 1 &&
                         w.holdings.front().slotAcross.size() == 1;
        check(one, "the dovetail has one slot");
        if (one) {
            // dovetail_pins_assembly.step (tests/fixtures/gen/FixtureSpecs.hpp).
            const double kPinX = 25, kPinY = 10, kPinDiameter = 6;
            const double kSeat = 26, kBaseTop = 20;
            const document::StockHolding& h = w.holdings.front();
            check(w.members.empty(), "no moving member");
            check(std::abs(std::abs(h.slotOffsets[0]) - kPinX) < 1e-6,
                  "the slot is where the pin is along the dovetail");
            check(std::abs(h.slotAcross[0] - kPinY) < 1e-6,
                  "and across it, towards the second flank");
            check(std::abs(h.slotWidth - kPinDiameter) < 1e-9, "as wide as the pin");
            const double tenon = (kSeat - kBaseTop) - 0.5;
            check(std::abs(h.tenonDepth() - tenon) < 1e-6, "the tenon stays off the floor");
        }
        std::printf("wizard dovetail test: %s\n", failed == 0 ? "all ok" : "FAILED");
        code = failed == 0 ? 0 : 17;
        QApplication::exit(code);
    });
    QApplication::exec();
    return code;
}

/// The stock prepared for a dovetail holding on the setup page, added as a model, and the model
/// resized on its page (DL-0113; --dovetail-blank-test). Saves the window with the setup and with
/// the model selected. The exit code of the test: 0 when all hold, 16 otherwise.
int dovetailBlankTest(ocam::gui::MainWindow& window, const QString& prefix) {
    using namespace ocam;
    MainWindowProbe probe(window);
    auto settle = [] {
        for (int i = 0; i < 10; ++i) {
            QApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    };
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        failed += ok ? 0 : 1;
    };
    const document::Document& doc = *probe.document();
    if (doc.project().setups.empty()) {
        std::fprintf(stderr, "the project needs a setup\n");
        return 2;
    }
    const Uuid setupId = doc.project().setups.front().id;

    // The setup page: the box is prepared, the tenon is told, and it can become a model.
    probe.selectFirstSetup();
    settle();
    auto* prepared = namedChild<QCheckBox>(window, QStringLiteral("setupStockPrepared"));
    check(prepared && prepared->isChecked(), "the setup page shows the stock as prepared");
    auto* tenon = namedChild<QLabel>(window, QStringLiteral("setupStockTenon"));
    check(tenon && tenon->text().contains(QStringLiteral("2 locating slot")),
          "the setup page tells the tenon and its two slots");
    if (tenon) {
        std::printf("tenon: %s\n", tenon->text().toUtf8().constData());
    }
    const auto stock = doc.stockShape(setupId);
    check(stock && stock->prepared && stock->prepared->problem.empty(),
          "the stock resolves prepared");
    check(window.grab().save(prefix + QStringLiteral("_setup.png")),
          "the setup page's screenshot is saved");
    auto* asModel = namedChild<QPushButton>(window, QStringLiteral("setupStockAsModel"));
    check(asModel != nullptr, "the setup page offers Add as a Model");
    if (!asModel || !stock || !stock->prepared) {
        return 16;
    }
    const std::size_t models = doc.project().models.size();
    asModel->click();
    settle();
    check(doc.project().models.size() == models + 1 && doc.project().models.back().blank,
          "Add as a Model adds a generated blank");
    if (doc.project().models.size() != models + 1 || !doc.project().models.back().blank) {
        return 16;
    }
    const Uuid blankId = doc.project().models.back().id;
    const auto box = doc.modelBounds(blankId);
    check(box && (box->min - stock->bounds().min).norm() < 1e-6 &&
              (box->max - stock->bounds().max).norm() < 1e-6,
          "the model is where the stock is");

    // The model page: its values, changed there.
    probe.selectModel(blankId);
    settle();
    auto* height = namedChild<gui::LengthSpinBox>(window, QStringLiteral("blankSizeZ"));
    auto* width = namedChild<gui::LengthSpinBox>(window, QStringLiteral("blankTenonWidth"));
    auto* angle = namedChild<QDoubleSpinBox>(window, QStringLiteral("blankAngleA"));
    check(height && width && angle, "the model page shows the blank's values");
    check(height && std::abs(height->mm() - 25.0) < 1e-6, "its height is the stock's");
    check(angle && std::abs(angle->value() - 60.0) < 1e-3, "its flank is at 60 degrees");
    if (height) {
        height->setMm(30.0);
        settle();
        const document::ModelEntry* entry = doc.project().findModel(blankId);
        check(entry && entry->blank && std::abs(entry->blank->size.z() - 30.0) < 1e-9,
              "a typed height makes the blank again");
        const cad::Model* solid = doc.model(blankId);
        check(solid && std::abs(solid->info().bounds.size().z() - 30.0) < 1e-6,
              "the model is 30 mm tall");
    }
    auto* slotsAt = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
    check(slotsAt && slotsAt->text() == QStringLiteral("-20:12, 20:12"),
          "the model page lists the slots' positions");
    if (slotsAt) {
        slotsAt->setText(QStringLiteral("-25:12, 10"));
        emit slotsAt->editingFinished();
        settle();
        const document::ModelEntry* entry = doc.project().findModel(blankId);
        check(entry && entry->blank &&
                  entry->blank->tenon.slotOffsets == std::vector<double>{-25.0, 10.0} &&
                  entry->blank->tenon.slotAcross == std::vector<double>{12.0, 0.0},
              "typed positions move the slots, along and across");
    }
    // Across, the sign is the side the slot opens to: a position a hair off the middle is not
    // shown as 0, so typed with another position along it keeps its side.
    if (slotsAt) {
        auto* tiny = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
        if (tiny) {
            tiny->setText(QStringLiteral("-25:12, 10:-0.0000000001"));
            emit tiny->editingFinished();
            settle();
        }
        tiny = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
        const document::ModelEntry* entry = doc.project().findModel(blankId);
        check(entry && entry->blank && entry->blank->tenon.slotAcross.size() == 2 &&
                  entry->blank->tenon.slotAcross[1] < 0.0,
              "a position a hair off the middle is taken");
        check(tiny && tiny->text().startsWith(QStringLiteral("-25:12, 10:-")),
              "and is not shown as on the middle");
        if (tiny) {
            std::printf("shown: %s\n", tiny->text().toUtf8().constData());
            QString moved = tiny->text();
            moved.replace(QStringLiteral(", 10:"), QStringLiteral(", 11:"));
            tiny->setText(moved);
            emit tiny->editingFinished();
            settle();
        }
        entry = doc.project().findModel(blankId);
        check(entry && entry->blank && entry->blank->tenon.slotAcross.size() == 2 &&
                  entry->blank->tenon.slotAcross[1] < 0.0 &&
                  entry->blank->tenon.slotOffsets[1] == 11.0,
              "moved along as shown, it still opens to the same side");
        // The slot before it deleted: it is still itself, by what it was shown as.
        tiny = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
        if (tiny) {
            tiny->setText(tiny->text().section(QLatin1Char(','), 1).trimmed());
            emit tiny->editingFinished();
            settle();
        }
        entry = doc.project().findModel(blankId);
        check(entry && entry->blank && entry->blank->tenon.slotOffsets.size() == 1 &&
                  entry->blank->tenon.slotOffsets[0] == 11.0 &&
                  entry->blank->tenon.slotAcrossAt(0) < 0.0,
              "with the slot before it deleted, it keeps its place and its side");
        // And a typed 0 across is 0: on the middle.
        tiny = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
        if (tiny) {
            tiny->setText(QStringLiteral("11:0"));
            emit tiny->editingFinished();
            settle();
        }
        entry = doc.project().findModel(blankId);
        check(entry && entry->blank && entry->blank->tenon.slotOffsets.size() == 1 &&
                  entry->blank->tenon.slotAcrossAt(0) == 0.0,
              "a typed 0 across puts the slot on the middle");
        // A position with more digits than a length is shown with: shown rounded, and kept as
        // it is when another slot is typed beside it.
        tiny = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
        if (tiny) {
            tiny->setText(QStringLiteral("-25.1234567:12.3456789"));
            emit tiny->editingFinished();
            settle();
        }
        tiny = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
        check(tiny && tiny->text() == QStringLiteral("-25.123:12.346"),
              "a position is shown rounded to a length's digits");
        if (tiny) {
            tiny->setText(tiny->text() + QStringLiteral(", 10"));
            emit tiny->editingFinished();
            settle();
        }
        entry = doc.project().findModel(blankId);
        check(entry && entry->blank && entry->blank->tenon.slotOffsets.size() == 2 &&
                  entry->blank->tenon.slotOffsets[0] == -25.1234567 &&
                  entry->blank->tenon.slotAcrossAt(0) == 12.3456789,
              "left as shown, the slot keeps its exact position");
        tiny = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
        if (tiny) {
            tiny->setText(QStringLiteral("-25:12, 10"));
            emit tiny->editingFinished();
            settle();
        }
    }
    check(namedChild<gui::LengthSpinBox>(window, QStringLiteral("blankSizeZ")) != nullptr,
          "the page still shows the blank after the changes");
    settle();
    // Every face of the blank picked in an operation, then one of its two slots taken out:
    // the blank has other faces, the picks that are lost are told in a message, and the page
    // (made again while the message is up) is still there after it.
    {
        const cad::Model* solid = doc.model(blankId);
        const document::ModelEntry* entry = doc.project().findModel(blankId);
        auto* changing = const_cast<document::Document*>(probe.document());
        if (solid && entry && entry->blank) {
            const int faces = cad::subShapeCount(*solid, cad::SubShapeType::Face);
            ::ocam::test::edit(*changing).modify("Pick the blank", [&](document::Project& p) {
                document::Operation op;
                op.name = "Every face";
                op.type = "pocket2d";
                for (int i = 1; i <= faces; ++i) {
                    document::ShapeRef ref;
                    ref.modelId = blankId;
                    ref.type = cad::SubShapeType::Face;
                    ref.index = i;
                    ref.signature = cad::signatureOf(*solid, ref.type, i);
                    op.geometry.push_back(ref);
                }
                p.findSetup(setupId)->operations.push_back(op);
            });
            settle();
            probe.selectModel(blankId);
            settle();
            bool told = false;
            QTimer::singleShot(300, qApp, [&told] {
                if (auto* asked = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                    told = asked->text().contains(QStringLiteral("could not be found again"));
                    std::printf("message: %s\n", asked->text().toUtf8().constData());
                    asked->accept();
                }
            });
            check(namedChild<gui::LengthSpinBox>(window, QStringLiteral("blankSlotDepth")) ==
                      nullptr,
                  "the model page has no slot depth: a slot is as deep as the tenon");
            auto* fewer = namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets"));
            check(fewer != nullptr, "the model page lists the slots");
            if (fewer) {
                fewer->setText(QStringLiteral("-25:12"));
                emit fewer->editingFinished();
                for (int i = 0; i < 60 && !told; ++i) {
                    QApplication::processEvents(QEventLoop::AllEvents, 20);
                }
                settle();
            }
            check(told, "the picks that are lost with the blank's other faces are told");
            const document::ModelEntry* now = doc.project().findModel(blankId);
            const auto& geometry = doc.project().findSetup(setupId)->operations.back().geometry;
            check(now && now->blank && now->blank->tenon.slotOffsets.size() == 1,
                  "the blank has one slot");
            int found = 0;
            const cad::Model* after = doc.model(blankId);
            for (const document::ShapeRef& g : geometry) {
                found += after && g.index >= 1 && g.index <= cad::subShapeCount(*after, g.type) &&
                                 g.signature == cad::signatureOf(*after, g.type, g.index)
                             ? 1
                             : 0;
            }
            std::printf("picks found again: %d of %d\n", found, faces);
            check(found >= 6, "the picks on the faces that are still there are kept");
            check(namedChild<QLineEdit>(window, QStringLiteral("blankSlotOffsets")) != nullptr,
                  "the page shows the blank after the message");
        }
    }
    check(window.grab().save(prefix + QStringLiteral("_model.png")),
          "the model page's screenshot is saved");
    std::printf("dovetail blank test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 16;
}

/// A model of the project as the first setup's stock, then placed against the part on its page
/// (DL-0096; --model-stock-test). The exit code of the test: 0 when all hold, 14 otherwise.
int modelStockTest(ocam::gui::MainWindow& window, const QString& step) {
    using namespace ocam;
    MainWindowProbe probe(window);
    auto settle = [] {
        for (int i = 0; i < 10; ++i) {
            QApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    };
    int failed = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        failed += ok ? 0 : 1;
    };
    const document::Document& doc = *probe.document();
    if (doc.project().setups.empty() || !doc.project().setups.front().modelId) {
        std::fprintf(stderr, "the project needs a setup with a part\n");
        return 2;
    }
    const Uuid partId = *doc.project().setups.front().modelId;
    // Imported as the menu does: kept in the background, then one command (ADR-0010).
    const document::Project beforeImport = doc.project();
    check(probe.importInBackground(step), "the import in the background succeeds");
    check(doc.project().models.size() == beforeImport.models.size() + 1, "the import adds a model");
    if (doc.project().models.size() != beforeImport.models.size() + 1) {
        return 14;
    }
    check(undoesExactly(window, beforeImport), "Undo and Redo of the import are exact");
    const Uuid stockId = doc.project().models.back().id;
    const QString stockData = QString::fromStdString(stockId.toString());
    settle();

    // The setup page: From model, then the model.
    probe.selectFirstSetup();
    settle();
    auto* shape = namedChild<QComboBox>(window, QStringLiteral("setupStockShape"));
    const int fromModel =
        shape ? shape->findData(static_cast<int>(document::StockKind::Model)) : -1;
    check(fromModel >= 0, "the stock shapes offer From model");
    if (fromModel < 0) {
        return 14;
    }
    shape->setCurrentIndex(fromModel);
    settle();
    auto* model = namedChild<QComboBox>(window, QStringLiteral("stockModel"));
    const int at = model ? model->findData(stockData) : -1;
    check(at >= 0, "the stock model list offers the imported model");
    check(model && model->findData(QString::fromStdString(partId.toString())) < 0,
          "the stock model list leaves the part out");
    if (at < 0) {
        return 14;
    }
    model->setCurrentIndex(at);
    settle();
    const document::Setup& setup = doc.project().setups.front();
    check(setup.stock.kind == document::StockKind::Model && setup.stock.model == stockId,
          "the setup's stock is the model");
    const auto resolved = doc.stockShape(setup.id);
    check(resolved && resolved->model == stockId, "the stock resolves to the model");
    auto* part = namedChild<QComboBox>(window, QStringLiteral("setupModel"));
    check(part && part->findData(stockData) < 0, "the part list leaves the stock model out");
    check(OcctViewProbe(*probe.view()).showsAsStock(stockId), "the view shows it as stock");

    // The model page: a turn typed as a number, then its top 2 mm above the part's.
    probe.selectModel(stockId);
    settle();
    check(namedChild<QPushButton>(window, QStringLiteral("modelAlign")) != nullptr,
          "the model page offers Align");
    auto* angle = namedChild<QDoubleSpinBox>(window, QStringLiteral("modelAngleZ"));
    check(angle != nullptr, "the model page shows its rotation");
    if (angle) {
        angle->setValue(90.0);
        settle();
        const document::ModelEntry* entry = doc.project().findModel(stockId);
        check(entry && (entry->placement.normalized().xAxis - Vec3::UnitY()).norm() < 1e-9,
              "a typed rotation turns the model");
    }
    auto* from = namedChild<QComboBox>(window, QStringLiteral("modelOffsetFrom"));
    auto* axis = namedChild<QComboBox>(window, QStringLiteral("modelOffsetAxis"));
    auto* side = namedChild<QComboBox>(window, QStringLiteral("modelOffsetSide"));
    auto* distance = namedChild<gui::LengthSpinBox>(window, QStringLiteral("modelOffsetDistance"));
    auto* apply = namedChild<QPushButton>(window, QStringLiteral("modelOffsetApply"));
    check(from && axis && side && distance && apply, "the model page offers Offset from");
    if (from && axis && side && distance && apply) {
        from->setCurrentIndex(from->findData(QString::fromStdString(partId.toString())));
        axis->setCurrentIndex(axis->findData(2));
        side->setCurrentIndex(side->findData(static_cast<int>(document::BoxSide::Max)));
        distance->setMm(2.0);
        apply->click();
        settle();
        const auto stockBox = doc.modelBounds(stockId);
        const auto partBox = doc.modelBounds(partId);
        check(stockBox && partBox && std::abs(stockBox->max.z() - partBox->max.z() - 2.0) < 1e-6,
              "its top is 2 mm above the part's");
        // Still numbers on the page.
        auto* z = namedChild<gui::LengthSpinBox>(window, QStringLiteral("modelOriginZ"));
        const document::ModelEntry* entry = doc.project().findModel(stockId);
        check(z && entry && std::abs(z->mm() - entry->placement.origin.z()) < 1e-3,
              "the placement shows as numbers");
    }
    std::fflush(stdout);
    return failed == 0 ? 0 : 14;
}

/// A long toolpath, built here rather than generated: the window has to open and scroll in about
/// the time of a short one. The exit code of the test.
int toolpathDataLongTest(ocam::gui::MainWindow& window, const QString& png) {
    constexpr int kMoves = 500000;
    auto path = std::make_shared<ocam::toolpath::Toolpath>();
    path->moves.reserve(kMoves);
    for (int i = 0; i < kMoves; ++i) {
        ocam::toolpath::Move m;
        m.kind = i % 2 == 0 ? ocam::toolpath::MoveKind::Linear : ocam::toolpath::MoveKind::ArcCW;
        m.end = ocam::Vec3(i % 1000, (i + 1) % 2, -1.0);
        m.center = ocam::Vec3(i % 1000, 0.0, -1.0);
        m.feedRate = 10.0;
        path->moves.push_back(m);
    }
    QElapsedTimer timer;
    timer.start();
    auto* dialog = new ocam::gui::ToolpathDataDialog(&window);
    dialog->setOperationName(QStringLiteral("Long"));
    dialog->showPath(path, ocam::LengthUnit::Millimeter);
    dialog->show();
    QApplication::processEvents();
    const qint64 opened = timer.restart();
    dialog->table()->scrollToBottom();
    QApplication::processEvents();
    const int bottom = dialog->table()->rowAt(dialog->table()->viewport()->height() - 1);
    const qint64 scrolled = timer.elapsed();
    std::printf("%d rows: opened in %lld ms, scrolled to the end in %lld ms\n",
                dialog->model()->rowCount(), static_cast<long long>(opened),
                static_cast<long long>(scrolled));
    std::fflush(stdout);
    if (dialog->model()->rowCount() != kMoves || bottom < kMoves - 2 || opened > 5000 ||
        scrolled > 5000) {
        std::fprintf(stderr, "too slow or short of rows (last row shown %d)\n", bottom);
        return 1;
    }
    return dialog->grab().save(png) ? 0 : 4;
}

// --hub-newer-release: the start hub says that release is out, and its "What's new" is this
// version's section of CHANGELOG.md, as text.
bool startHubShows(const QWidget& hub, const QString& newer) {
    const auto* update = hub.findChild<QLabel*>(QStringLiteral("startHubUpdate"));
    const auto* news = hub.findChild<QTextBrowser*>(QStringLiteral("startHubNews"));
    if (!update || !news) {
        std::fprintf(stderr, "the start hub has no update label or news\n");
        return false;
    }
    bool ok = true;
    if (!update->isVisible() || !update->text().contains(newer)) {
        std::fprintf(stderr, "the start hub does not say that %s is out: \"%s\"\n",
                     qPrintable(newer), qPrintable(update->text()));
        ok = false;
    }
    QFile file(QStringLiteral(":/changelog/CHANGELOG.md"));
    const QByteArray changelog = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    const QString section = QString::fromStdString(ocam::changelogSection(
        std::string_view(changelog.constData(), static_cast<std::size_t>(changelog.size())),
        ocam::kVersionString));
    // The section as Markdown renders it, compared as text.
    QTextDocument expected;
    expected.setMarkdown(section);
    const QString wanted = expected.toPlainText().simplified();
    const QString shown = news->toPlainText().simplified();
    std::printf("what's new: %s\n", qPrintable(shown.left(120)));
    if (wanted.isEmpty()) {
        std::fprintf(stderr, "CHANGELOG.md has no section for %s\n", ocam::kVersionString.data());
        ok = false;
    } else if (!shown.contains(wanted)) {
        std::fprintf(stderr, "the start hub's what's new is not the %s section of CHANGELOG.md\n",
                     ocam::kVersionString.data());
        ok = false;
    }
    std::fflush(stdout);
    return ok;
}

} // namespace

int main(int argc, char** argv) {
    // Qt's own file dialogs, which the checks can answer on every system.
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    ocam::gui::prepareApplication();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("OxCAM GUI checks"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption smokeTest(QStringLiteral("smoke-test"),
                                       QStringLiteral("Open the file, render, and exit."));
    const QCommandLineOption screenshot(
        QStringLiteral("screenshot"),
        QStringLiteral("With --smoke-test, save the 3D view to <file>."), QStringLiteral("file"));
    const QCommandLineOption screenshotWindow(
        QStringLiteral("screenshot-window"),
        QStringLiteral("With --smoke-test, save the whole window to <file>."),
        QStringLiteral("file"));
    const QCommandLineOption screenshotTools(
        QStringLiteral("screenshot-tools"),
        QStringLiteral("Save the tool library dialog for the given library to <file> and exit."),
        QStringLiteral("file"));
    const QCommandLineOption screenshotToolLibraries(
        QStringLiteral("screenshot-tool-libraries"),
        QStringLiteral("Save the Tool Library window listing the given libraries, the first one "
                       "shown, to <file> and exit."),
        QStringLiteral("file"));
    parser.addOption(screenshotToolLibraries);
    const QCommandLineOption selectFolder(
        QStringLiteral("select-folder"),
        QStringLiteral("With --screenshot-tool-libraries, select the row of the folder <path>."),
        QStringLiteral("path"));
    parser.addOption(selectFolder);
    const QCommandLineOption importToolFiles(
        QStringLiteral("import-tools"),
        QStringLiteral("With --screenshot-tool-libraries, import the exported tool library "
                       "<json> into the library shown (repeat for more files)."),
        QStringLiteral("json"));
    parser.addOption(importToolFiles);
    const QCommandLineOption screenshotImportReport(
        QStringLiteral("screenshot-import-report"),
        QStringLiteral("With --import-tools, save the import report to <file>."),
        QStringLiteral("file"));
    parser.addOption(screenshotImportReport);
    const QCommandLineOption showNote(
        QStringLiteral("show-note"),
        QStringLiteral("With --import-tools, show the tool of the report's first note whose "
                       "tool has <text> in its name."),
        QStringLiteral("text"));
    parser.addOption(showNote);
    parser.addOption(smokeTest);
    parser.addOption(screenshot);
    parser.addOption(screenshotWindow);
    const QCommandLineOption screenshotOpenNotes(
        QStringLiteral("screenshot-open-notes"),
        QStringLiteral("With --smoke-test, save the \"Check these operations\" box the file "
                       "opened with to <file>; fail without one."),
        QStringLiteral("file"));
    parser.addOption(screenshotOpenNotes);
    const QCommandLineOption screenshotPost(
        QStringLiteral("screenshot-post"),
        QStringLiteral(
            "With --smoke-test, post process the first setup and save the dialog to <file>."),
        QStringLiteral("file"));
    parser.addOption(screenshotPost);
    const QCommandLineOption screenshotPostSettings(
        QStringLiteral("screenshot-post-settings"),
        QStringLiteral("With --screenshot-post, also save the post settings dialog (shown before "
                       "posting, then accepted) to <file>."),
        QStringLiteral("file"));
    parser.addOption(screenshotPostSettings);
    const QCommandLineOption screenshotSim(
        QStringLiteral("screenshot-sim"),
        QStringLiteral(
            "With --smoke-test, simulate the current setup and save the 3D view to <file>."),
        QStringLiteral("file"));
    parser.addOption(screenshotSim);
    const QCommandLineOption simLastSetup(
        QStringLiteral("sim-last-setup"),
        QStringLiteral("With --screenshot-sim, simulate the last setup instead of the first."));
    parser.addOption(simLastSetup);
    const QCommandLineOption simResolution(
        QStringLiteral("sim-resolution"),
        QStringLiteral("With --screenshot-sim, simulate at this ray spacing in mm (not saved)."),
        QStringLiteral("mm"));
    parser.addOption(simResolution);
    const QCommandLineOption simPosition(
        QStringLiteral("sim-position"),
        QStringLiteral("With --screenshot-sim, show operation <op> after <move> moves."),
        QStringLiteral("op:move"));
    parser.addOption(simPosition);
    const QCommandLineOption simHideMachine(
        QStringLiteral("sim-hide-machine"),
        QStringLiteral("With --sim-position, hide the machine (saved in the settings)."));
    parser.addOption(simHideMachine);
    const QCommandLineOption simLook(
        QStringLiteral("sim-look"),
        QStringLiteral("With --screenshot-sim, look from this direction (Z up) and fit the view "
                       "before the screenshot."),
        QStringLiteral("x,y,z"));
    parser.addOption(simLook);
    const QCommandLineOption simBetween(
        QStringLiteral("sim-between"),
        QStringLiteral("With --sim-position <op>:0, show the machine <seconds> into its moves "
                       "before the operation's first, and print where the tool is."),
        QStringLiteral("seconds"));
    parser.addOption(simBetween);
    const QCommandLineOption simPlay(
        QStringLiteral("sim-play"),
        QStringLiteral("With --screenshot-sim, play for <seconds> (after --sim-position), pause "
                       "and print how far playback got."),
        QStringLiteral("seconds"));
    parser.addOption(simPlay);
    const QCommandLineOption simStopOnCollision(
        QStringLiteral("sim-stop-on-collision"),
        QStringLiteral("With --screenshot-sim, play to the end with Stop on collision, playing on "
                       "at each stop, and check that it stops at every collision in order."));
    parser.addOption(simStopOnCollision);
    const QCommandLineOption simPlayOpStart(
        QStringLiteral("sim-play-op-start"),
        QStringLiteral("With --sim-position <op>:0, play from the operation's start and check it "
                       "starts at its first move; then play into it from the operation before and "
                       "check the moves between them show, labelled."));
    parser.addOption(simPlayOpStart);
    const QCommandLineOption simKeys(
        QStringLiteral("sim-keys"),
        QStringLiteral("With --sim-position, press the playback keys in the 3D view and check "
                       "where each one goes."));
    parser.addOption(simKeys);
    const QCommandLineOption machinePart(
        QStringLiteral("machine-part"),
        QStringLiteral("With --screenshot-sim, hide (0) or show (1) a part of the machine."),
        QStringLiteral("name=0|1"));
    parser.addOption(machinePart);
    const QCommandLineOption screenshotClosedSim(
        QStringLiteral("screenshot-closed-sim"),
        QStringLiteral("With --screenshot-sim, close the simulation and save the 3D view to "
                       "<file>."),
        QStringLiteral("file"));
    parser.addOption(screenshotClosedSim);
    const QCommandLineOption screenshotSimPanel(
        QStringLiteral("screenshot-sim-panel"),
        QStringLiteral("With --screenshot-sim, save the simulation panel to <file>, its dock "
                       "floated at the height of a panel docked alone."),
        QStringLiteral("file"));
    parser.addOption(screenshotSimPanel);
    const QCommandLineOption simPaths(
        QStringLiteral("sim-paths"),
        QStringLiteral("With --screenshot-sim, show the toolpaths over the stock: none, all or "
                       "trail (the trail as long as <length> mm when given, 0 for all of it)."),
        QStringLiteral("none|all|trail[:length]"));
    parser.addOption(simPaths);
    const QCommandLineOption simNewProjectTest(
        QStringLiteral("sim-new-project-test"),
        QStringLiteral("With --screenshot-sim, start a new project while simulating: simulation "
                       "mode must end."));
    parser.addOption(simNewProjectTest);
    const QCommandLineOption newTool(
        QStringLiteral("new-tool"),
        QStringLiteral("With --screenshot-tools, add a tool of <type> (e.g. bull_nose_end_mill) "
                       "first, as the Add button does."),
        QStringLiteral("type"));
    parser.addOption(newTool);
    const QCommandLineOption showHolders(
        QStringLiteral("show-holders"),
        QStringLiteral("With --screenshot-tools, show the holders tab."));
    parser.addOption(showHolders);
    const QCommandLineOption newTurningHolder(
        QStringLiteral("new-turning-holder"),
        QStringLiteral("With --screenshot-tools, add an ISO turning holder (shank or boring)."),
        QStringLiteral("kind"));
    parser.addOption(newTurningHolder);
    const QCommandLineOption pressEnter(
        QStringLiteral("press-enter"),
        QStringLiteral("With --screenshot-tools, press Enter in the tool's name; exit 5 when that "
                       "changes the tool list."));
    parser.addOption(pressEnter);
    const QCommandLineOption selectTool(
        QStringLiteral("select-tool"),
        QStringLiteral("With --screenshot-tools, select the tool numbered <n>."),
        QStringLiteral("n"));
    parser.addOption(selectTool);
    const QCommandLineOption toolSearch(
        QStringLiteral("tool-search"),
        QStringLiteral("With --screenshot-tools, filter the tool list by <text>."),
        QStringLiteral("text"));
    parser.addOption(toolSearch);
    const QCommandLineOption toolTypeFilter(
        QStringLiteral("tool-type"),
        QStringLiteral("With --screenshot-tools, show one family (milling, hole_making, turning) "
                       "or one tool type (e.g. drill)."),
        QStringLiteral("id"));
    parser.addOption(toolTypeFilter);
    const QCommandLineOption toolDiameter(
        QStringLiteral("tool-diameter"),
        QStringLiteral("With --screenshot-tools, show diameters from <min> to <max> mm (0 = no "
                       "limit)."),
        QStringLiteral("min:max"));
    parser.addOption(toolDiameter);
    const QCommandLineOption screenshotPresets(
        QStringLiteral("screenshot-presets"),
        QStringLiteral("With --screenshot-tools, also save the first tool's preset editor to "
                       "<file>."),
        QStringLiteral("file"));
    parser.addOption(screenshotPresets);
    const QCommandLineOption screenshotHolderImport(
        QStringLiteral("screenshot-holder-import"),
        QStringLiteral("Save the holder import dialog for the STEP file to <file>, exit."),
        QStringLiteral("file"));
    parser.addOption(screenshotHolderImport);
    const QCommandLineOption selectSetup(
        QStringLiteral("select-setup"),
        QStringLiteral("With --smoke-test, select the first setup before taking screenshots."));
    parser.addOption(selectSetup);
    const QCommandLineOption selectModel(
        QStringLiteral("select-model"),
        QStringLiteral("With --smoke-test, select the n-th model (from 0) before taking "
                       "screenshots; 'blank' adds the first setup's prepared stock as a model "
                       "and selects it."),
        QStringLiteral("n|blank"));
    parser.addOption(selectModel);
    const QCommandLineOption screenshotProperties(
        QStringLiteral("screenshot-properties"),
        QStringLiteral("With --smoke-test, save the Properties panel to <file>, its dock floated "
                       "at --properties-size, then exit."),
        QStringLiteral("file"));
    parser.addOption(screenshotProperties);
    const QCommandLineOption propertiesSize(
        QStringLiteral("properties-size"),
        QStringLiteral("With --screenshot-properties, the floated dock's size (default 360x1100)."),
        QStringLiteral("w>x<h"), QStringLiteral("360x1100"));
    parser.addOption(propertiesSize);
    const QCommandLineOption screenshotPlacement(
        QStringLiteral("screenshot-placement"),
        QStringLiteral("With --smoke-test, place the first setup on its machine, save the window "
                       "to <png>, exit."),
        QStringLiteral("png"));
    parser.addOption(screenshotPlacement);
    const QCommandLineOption placeWork(
        QStringLiteral("place-work"),
        QStringLiteral("With --screenshot-placement, click this WCS point of the work first."),
        QStringLiteral("x,y,z"));
    parser.addOption(placeWork);
    const QCommandLineOption placeOn(
        QStringLiteral("place-on"),
        QStringLiteral("With --screenshot-placement, click this machine-zero point."),
        QStringLiteral("x,y,z"));
    parser.addOption(placeOn);
    const QCommandLineOption placeBox(
        QStringLiteral("place-box"),
        QStringLiteral("With --screenshot-placement, mount by a stock box point: click point k "
                       "(x + 3 y + 9 z, 0 min, 1 centre, 2 max) of the box drawn."),
        QStringLiteral("k"));
    parser.addOption(placeBox);
    const QCommandLineOption placeDrag(
        QStringLiteral("place-drag"),
        QStringLiteral("With --screenshot-placement, after the clicks, drag the handle: the work "
                       "turned 33 degrees about its up and moved 10 mm along machine X."));
    parser.addOption(placeDrag);
    const QCommandLineOption placeMouseDrag(
        QStringLiteral("place-mouse-drag"),
        QStringLiteral("With --screenshot-placement, after the clicks, drag a ring or an arrow of "
                       "the handle with the mouse."),
        QStringLiteral("ring|arrow"));
    parser.addOption(placeMouseDrag);
    const QCommandLineOption placeUndo(
        QStringLiteral("place-undo"),
        QStringLiteral("With --screenshot-placement, after the drag, Edit > Undo, then Redo."));
    parser.addOption(placeUndo);
    const QCommandLineOption selectOperation(
        QStringLiteral("select-operation"),
        QStringLiteral("With --smoke-test, select operation <n> (0-based) of the first setup."),
        QStringLiteral("n"));
    parser.addOption(selectOperation);
    const QCommandLineOption panelTab(
        QStringLiteral("panel-tab"),
        QStringLiteral("With --select-operation, show the operation page's tab <key> (cutting, "
                       "geometry, orientation, heights or settings)."),
        QStringLiteral("key"));
    parser.addOption(panelTab);
    const QCommandLineOption toolpathData(
        QStringLiteral("toolpath-data-test"),
        QStringLiteral("With --select-operation, open Show Toolpath Data from the operation's "
                       "right-click menu, check it against the toolpath and save it to <file>."),
        QStringLiteral("file"));
    parser.addOption(toolpathData);
    const QCommandLineOption toolpathDataExpect(
        QStringLiteral("toolpath-data-expect"),
        QStringLiteral(
            "With --toolpath-data-test, a move type the list must have, or \"refused\"."),
        QStringLiteral("text"));
    parser.addOption(toolpathDataExpect);
    const QCommandLineOption toolpathDataLong(
        QStringLiteral("toolpath-data-long"),
        QStringLiteral("With --smoke-test, list 500000 moves and save the window to <file>."),
        QStringLiteral("file"));
    parser.addOption(toolpathDataLong);
    const QCommandLineOption projectView(
        QStringLiteral("project-view-test"),
        QStringLiteral("With --smoke-test, check the project tree's times, the tool picker, the "
                       "tool library window (saved to <file>) and F5 on operation 1."),
        QStringLiteral("file"));
    parser.addOption(projectView);
    const QCommandLineOption chooseTool(
        QStringLiteral("choose-tool-test"),
        QStringLiteral("With --smoke-test and --tool-library, choose a tool for operation 1 from "
                       "the library: check the Select button, save the window to <file>."),
        QStringLiteral("file"));
    parser.addOption(chooseTool);
    const QCommandLineOption toolPicksHoles(
        QStringLiteral("tool-picks-holes-test"),
        QStringLiteral("With --smoke-test of the holes project and --tool-library: a tool chosen "
                       "for a new drilling operation starts picking its holes on Geometry, not "
                       "for one with holes; save the panel while picking to <file> (#182)."),
        QStringLiteral("file"));
    parser.addOption(toolPicksHoles);
    const QCommandLineOption toolLibrary(
        QStringLiteral("tool-library"),
        QStringLiteral("With --choose-tool-test, the tool library <lib> to choose from."),
        QStringLiteral("lib"));
    parser.addOption(toolLibrary);
    const QCommandLineOption colorScheme(
        QStringLiteral("color-scheme"),
        QStringLiteral(
            "Choose the theme (system, light or dark) as Preferences does, and keep it."),
        QStringLiteral("scheme"));
    parser.addOption(colorScheme);
    const QCommandLineOption expectDark(
        QStringLiteral("expect-interface"),
        QStringLiteral("Exit 0 when the interface shows <look> (light or dark) once the theme is "
                       "applied, 13 otherwise."),
        QStringLiteral("look"));
    parser.addOption(expectDark);
    const QCommandLineOption modelStock(
        QStringLiteral("model-stock-test"),
        QStringLiteral("With --smoke-test of a project with a part: import <step>, make it the "
                       "first setup's stock on the setup page, then turn it and put its top 2 mm "
                       "above the part's on its page; exit 0 when all hold, 14 otherwise."),
        QStringLiteral("step"));
    parser.addOption(modelStock);
    const QCommandLineOption dovetailBlank(
        QStringLiteral("dovetail-blank-test"),
        QStringLiteral("With --smoke-test of the dovetail project: the setup page's prepared "
                       "stock, Add as a Model, and the blank resized on the model's page; saves "
                       "<prefix>_setup.png and <prefix>_model.png; exit 0 when all hold, 16 "
                       "otherwise."),
        QStringLiteral("prefix"));
    parser.addOption(dovetailBlank);
    const QCommandLineOption wizardDovetail(
        QStringLiteral("wizard-dovetail-test"),
        QStringLiteral("With --workholding-step of a dovetail fixture with a locating pin: the "
                       "wizard's dovetail questions, Clear, and the pin's slot; saves the last "
                       "page to <png>; exit 0 when all hold, 17 otherwise."),
        QStringLiteral("png"));
    parser.addOption(wizardDovetail);
    const QCommandLineOption workholdingEditorKind(
        QStringLiteral("workholding-editor-test"),
        QStringLiteral("With --workholding-step of a dovetail fixture with a locating pin: the "
                       "workholding editor's page for a kind; saves the dialog to <png>; exit 0 "
                       "when all hold, 17 otherwise."),
        QStringLiteral("png"));
    parser.addOption(workholdingEditorKind);
    const QCommandLineOption lockTestOption(
        QStringLiteral("lock-test"),
        QStringLiteral("With --smoke-test: copy the project to <copy.ocam> and open it; exit 0 "
                       "when the window holds its lock and gives it back for a new document, "
                       "15 otherwise."),
        QStringLiteral("copy.ocam"));
    parser.addOption(lockTestOption);
    const QCommandLineOption agentAttach(
        QStringLiteral("agent-attach-test"),
        QStringLiteral("With --smoke-test of a project of the test's own: drive "
                       "<oxcam-cli> mcp --attach against the window; exit 0 when all checks "
                       "hold, 16 otherwise."),
        QStringLiteral("oxcam-cli"));
    parser.addOption(agentAttach);
    const QCommandLineOption toolpathIssues(
        QStringLiteral("toolpath-issues-test"),
        QStringLiteral("With --select-operation, exit 0 when the box at the top of the operation's "
                       "page shows <kind>: none, warning or error."),
        QStringLiteral("kind"));
    parser.addOption(toolpathIssues);
    const QCommandLineOption stockWait(
        QStringLiteral("stock-wait-test"),
        QStringLiteral("With --smoke-test, change the first operation (and again while it "
                       "generates): exit 0 when the operations that work on the stock wait for "
                       "it and the toolpaths generate in setup order; 20 otherwise."));
    parser.addOption(stockWait);
    const QCommandLineOption tappingFeed(
        QStringLiteral("tapping-feed-test"),
        QStringLiteral("With --select-operation of a tapping operation, exit 0 when its Feed row "
                       "shows the posted G84's F, with the pitch and the spindle speed, also at a "
                       "new spindle speed; 18 otherwise."));
    parser.addOption(tappingFeed);
    const QCommandLineOption coolantCheck(
        QStringLiteral("coolant-test"),
        QStringLiteral("With --select-operation, exit 0 when the Cutting tab's Coolant list is the "
                       "machine's options with its groups' names, a choice is the operation's own "
                       "until Reset to preset, and a coolant the machine lacks is shown with the "
                       "refusal; 19 otherwise."));
    parser.addOption(coolantCheck);
    const QCommandLineOption screenshotTooltip(
        QStringLiteral("screenshot-tooltip"),
        QStringLiteral("With --select-operation, show the tooltip of --tooltip-of, save it to "
                       "<png>, then exit."),
        QStringLiteral("png"));
    parser.addOption(screenshotTooltip);
    const QCommandLineOption tooltipOf(
        QStringLiteral("tooltip-of"),
        QStringLiteral("With --screenshot-tooltip, the field: a parameter's key or 'type' (the "
                       "operation's Type list); <field>=<item> for an item of a list, by value."),
        QStringLiteral("field[=item]"));
    parser.addOption(tooltipOf);
    const QCommandLineOption checkBoxText(
        QStringLiteral("check-box-text-test"),
        QStringLiteral("With --select-operation of a drilling operation, exit 0 when the text "
                       "beside its Geometry tab's same-size box follows the box's enabled state, "
                       "ticks the box when clicked, and goes away with the box when another "
                       "operation is selected; 21 otherwise."));
    parser.addOption(checkBoxText);
    const QCommandLineOption setChoice(
        QStringLiteral("set-choice"),
        QStringLiteral("With --select-operation, choose <key>=<value> in a parameter's list (or "
                       "a list by its object name), by its value or its text."),
        QStringLiteral("key=value"));
    parser.addOption(setChoice);
    const QCommandLineOption setFlag(
        QStringLiteral("set-flag"),
        QStringLiteral("With --select-operation, tick (on) or clear (off) a parameter's box: "
                       "<key>=on|off."),
        QStringLiteral("key=on|off"));
    parser.addOption(setFlag);
    const QCommandLineOption expectParams(
        QStringLiteral("expect-params"),
        QStringLiteral("With --select-operation, exit 0 when the operation's page shows these "
                       "parameters (comma-separated keys, or widgets' object names; key@tab: on "
                       "that tab) and not those of --expect-no-params, else 11."),
        QStringLiteral("keys"));
    parser.addOption(expectParams);
    const QCommandLineOption expectTabs(
        QStringLiteral("expect-tabs"),
        QStringLiteral("With --expect-params: the operation's page has exactly these tabs "
                       "(comma-separated keys, in order)."),
        QStringLiteral("keys"));
    parser.addOption(expectTabs);
    const QCommandLineOption expectNoParams(
        QStringLiteral("expect-no-params"),
        QStringLiteral("With --expect-params: parameters the page must not show."),
        QStringLiteral("keys"));
    parser.addOption(expectNoParams);
    const QCommandLineOption reselectTest(
        QStringLiteral("reselect-test"),
        QStringLiteral("With --smoke-test, show the in-process stock of operation 0 at a new "
                       "resolution, pick operation 1 and 0 again while it is simulated and fail "
                       "if the simulation starts over."));
    parser.addOption(reselectTest);
    const QCommandLineOption pickTest(
        QStringLiteral("pick-test"),
        QStringLiteral("With --smoke-test, click the centre of the 3D view in the top view and "
                       "fail unless a face is selected."));
    parser.addOption(pickTest);
    const QCommandLineOption wheelTest(
        QStringLiteral("wheel-test"),
        QStringLiteral("With --select-setup, turn the mouse wheel over a spin box of the setup "
                       "page: fail if it changes while not focused, or does not while focused."));
    parser.addOption(wheelTest);
    const QCommandLineOption stockPositionTest(
        QStringLiteral("stock-position-test"),
        QStringLiteral("With --select-setup (a box offset from the part), check the stock's "
                       "position rows: none offset from the part, a reference and offset per "
                       "axis for fixed box stock, the axis only for a cylinder."));
    parser.addOption(stockPositionTest);
    const QCommandLineOption turretEditTest(
        QStringLiteral("turret-edit-test"),
        QStringLiteral("With --smoke-test and --select-setup: work the setup page's turret: add a "
                       "tool that rides along, move a station, set a tool's tip, take the tool "
                       "out; print what the project has after each."));
    parser.addOption(turretEditTest);
    const QCommandLineOption stationToolsTest(
        QStringLiteral("station-tools-test"),
        QStringLiteral("With --smoke-test of the turret project, --select-setup and "
                       "--fittings-folder <empty dir>: odd stations taking milling units only, "
                       "put tools and blocks on stations through the turret's lists' pop-ups."));
    parser.addOption(stationToolsTest);
    const QCommandLineOption setupMachineListTest(
        QStringLiteral("setup-machine-list-test"),
        QStringLiteral("With --smoke-test of the turret project, --select-setup, --settings-dir "
                       "of its own and --fittings-folder: open the libraries from the setup "
                       "page's lists (Manage machine library..., Manage blocks...), use a machine "
                       "for the setup, close them."));
    parser.addOption(setupMachineListTest);
    const QCommandLineOption turretPreviewTest(
        QStringLiteral("turret-preview-test"),
        QStringLiteral("With --smoke-test of the turret project, --select-setup and "
                       "--fittings-folder <empty dir>: show the turret preview from the setup "
                       "page, choose stations from the table and the preview, check where the "
                       "turret stands. With --screenshot-window, also save the preview's view "
                       "beside it (_preview)."));
    parser.addOption(turretPreviewTest);
    const QCommandLineOption sketchTest(
        QStringLiteral("sketch-test"),
        QStringLiteral("With --smoke-test: draw and constrain a boundary sketch in the sketch "
                       "mode, save the window to <png>, finish it, check the project (DL-0105)."),
        QStringLiteral("png"));
    parser.addOption(sketchTest);
    const QCommandLineOption turretStationWrapTest(
        QStringLiteral("turret-station-wrap-test"),
        QStringLiteral("With --smoke-test of the turret project and --select-setup: open the "
                       "turret window, step its station past the last station and below 1 "
                       "(arrows, keys, wheel); fail unless it comes round, and a number typed "
                       "out of range is refused (#47)."));
    parser.addOption(turretStationWrapTest);
    const QCommandLineOption turretWindowShot(
        QStringLiteral("turret-window"),
        QStringLiteral("With --smoke-test, --select-setup and --screenshot-window: open the "
                       "setup's turret window on <station> and save it, the preview's view "
                       "beside it (_preview)."),
        QStringLiteral("station"));
    parser.addOption(turretWindowShot);
    const QCommandLineOption setupMachineListClose(
        QStringLiteral("setup-machine-list-close"),
        QStringLiteral("With --setup-machine-list-test: close the machine library instead of "
                       "using a machine, then open and close the blocks and centres libraries."));
    parser.addOption(setupMachineListClose);
    const QCommandLineOption setupMachineListBuiltin(
        QStringLiteral("setup-machine-list-builtin"),
        QStringLiteral("With --setup-machine-list-test: use another built-in machine for the "
                       "setup from the machine library (Show built-ins), instead of the user's."));
    parser.addOption(setupMachineListBuiltin);
    const QCommandLineOption fittingsFolder(
        QStringLiteral("fittings-folder"),
        QStringLiteral("Use <dir> as the turret block and centre library for this run."),
        QStringLiteral("dir"));
    parser.addOption(fittingsFolder);
    const QCommandLineOption showBuiltinsTest(
        QStringLiteral("show-builtins-test"),
        QStringLiteral("With --settings-dir of its own: the machine and block libraries and the "
                       "post choice of the project's first setup, their Show built-ins box off "
                       "then ticked; print, exit."),
        QStringLiteral("project"));
    parser.addOption(showBuiltinsTest);
    const QCommandLineOption orientationTestOption(
        QStringLiteral("orientation-test"),
        QStringLiteral("With --smoke-test of the turret project and --select-setup: check the view "
                       "follows how the setup's machine stands (the cube, the standard views, a "
                       "click on the cube), make it a vertical lathe and then none; with "
                       "--screenshot-window, save the 3D view as each lathe."));
    parser.addOption(orientationTestOption);
    const QCommandLineOption limitsTestOption(
        QStringLiteral("limits-test"),
        QStringLiteral("With --smoke-test of the rotary project: set the wrapped pocket's Front "
                       "and Back limits on its Heights tab (reference, offset, end, Pick) and "
                       "check the operation and the rings in the view."));
    parser.addOption(limitsTestOption);
    const QCommandLineOption orbitTestOption(
        QStringLiteral("orbit-test"),
        QStringLiteral("With --smoke-test of the rotary project and --select-setup: left drags "
                       "orbit as a turntable about the point under the cursor and never roll the "
                       "view, in a mill, a turned WCS, a lathe and the simulation (#254); "
                       "--screenshot-window saves a drag with the centre's marker."));
    parser.addOption(orbitTestOption);
    const QCommandLineOption viewResizeTestOption(
        QStringLiteral("view-resize-test"),
        QStringLiteral("With --smoke-test: resize the window while the view turns to a standard "
                       "view, check the camera keeps the view's shape and that a resize is "
                       "followed by one more redraw (#584)."));
    parser.addOption(viewResizeTestOption);
    const QCommandLineOption operationOrientationTestOption(
        QStringLiteral("operation-orientation-test"),
        QStringLiteral("With --smoke-test of the 3+2 plate project: Z ⟂ face on the front face "
                       "turns the first operation's tool axis and leaves its origin at the WCS "
                       "origin; a typed Tilt turns it; Reset orientation clears it (#90)."));
    parser.addOption(operationOrientationTestOption);
    const QCommandLineOption setupDoubleClickTestOption(
        QStringLiteral("setup-double-click-test"),
        QStringLiteral("With --smoke-test of the rotary project and --select-setup: add a 3-axis, "
                       "a turned-WCS and a lathe setup, double-click each setup in the project "
                       "tree and check the view is Alt+7's for it; a single click only selects."));
    parser.addOption(setupDoubleClickTestOption);
    const QCommandLineOption treeOrganizeTestOption(
        QStringLiteral("tree-organize-test"),
        QStringLiteral("With --smoke-test of the rotary project: select several toolpaths, drag "
                       "them to another setup and back, drag a setup, copy, paste and delete in "
                       "the project tree (#140)."));
    parser.addOption(treeOrganizeTestOption);
    const QCommandLineOption patternFolderTestOption(
        QStringLiteral("pattern-folder-test"),
        QStringLiteral("With --smoke-test of the sample project: make a pattern folder, drag "
                       "Pocket into it, set a 3 x 2 grid with instance 4 skipped on its page; "
                       "check the tree, undo steps and time estimate, save the view as <png> "
                       "(#220)."),
        QStringLiteral("png"));
    parser.addOption(patternFolderTestOption);
    const QCommandLineOption heightPickTestOption(
        QStringLiteral("height-pick-test"),
        QStringLiteral("With --smoke-test of the dome project: choose \"Picked face / edge…\" in "
                       "its 3D roughing's Bottom height, cancel the pick, choose it again and "
                       "pick a face; then with the face selected, it waits (#89, #437)."));
    parser.addOption(heightPickTestOption);
    const QCommandLineOption heightChipTestOption(
        QStringLiteral("height-chip-test"),
        QStringLiteral("With --smoke-test of the dome project: the 3D roughing's heights drawn "
                       "as planes on its Heights tab, and a picked Bottom's chip: highlight, "
                       "clear, missing (#195)."));
    parser.addOption(heightChipTestOption);
    const QCommandLineOption heightHolesTestOption(
        QStringLiteral("height-holes-test"),
        QStringLiteral("With --smoke-test of the holes project: its Drill's and Tap's heights from "
                       "WCS zero are rings at each hole where generation puts them (#195)."));
    parser.addOption(heightHolesTestOption);
    const QCommandLineOption heightSpindleTestOption(
        QStringLiteral("height-spindle-test"),
        QStringLiteral("With --smoke-test of the bored project: its spindle Drill's heights are "
                       "rings on the axis at its generated cycle's heights (#195)."));
    parser.addOption(heightSpindleTestOption);
    const QCommandLineOption pickHidesStockTestOption(
        QStringLiteral("pick-hides-stock-test"),
        QStringLiteral("With --smoke-test of the dome project: with the in-process stock on, a "
                       "height pick hides it while it waits; Esc, a pick or another operation "
                       "shows it again; an error alone does not hide it (#150)."));
    parser.addOption(pickHidesStockTestOption);
    const QCommandLineOption pickHidesToolpathsTestOption(
        QStringLiteral("pick-hides-toolpaths-test"),
        QStringLiteral("With --smoke-test of the sample project: with View > Toolpaths on the "
                       "selected operation, a geometry Select and a height Pick hide every "
                       "toolpath while they wait; Done, Esc and a pick show them again (#196)."));
    parser.addOption(pickHidesToolpathsTestOption);
    const QCommandLineOption pickHidesAllStockTestOption(
        QStringLiteral("pick-hides-all-stock-test"),
        QStringLiteral("With --smoke-test of the sample project: no stock is drawn while a pick "
                       "waits (the box's outline with Stock Outline While Picking on), and it "
                       "comes back after (#225); <step> is the stock model."),
        QStringLiteral("step"));
    parser.addOption(pickHidesAllStockTestOption);
    const QCommandLineOption insertTestOption(
        QStringLiteral("insert-test"),
        QStringLiteral("With --smoke-test of the sample project: G-code inserts added from the "
                       "G-code menu and from a snippet, shown, posted and updated (#247)."));
    parser.addOption(insertTestOption);
    const QCommandLineOption screenshotSnippetsOption(
        QStringLiteral("screenshot-snippets"),
        QStringLiteral("With --smoke-test of the sample project: save the Snippet Library and an "
                       "insert's page as <prefix>_library.png and <prefix>_insert.png."),
        QStringLiteral("prefix"));
    parser.addOption(screenshotSnippetsOption);
    const QCommandLineOption inspectionTestOption(
        QStringLiteral("inspection-test"),
        QStringLiteral("With --smoke-test of hole_plate.step: an inspection plan made on the "
                       "Inspection page, a part recorded, undo, and the PDF and CSV exports "
                       "(#307); with --screenshot-window, pictures of the steps."));
    parser.addOption(inspectionTestOption);
    const QCommandLineOption inspectionDefaultsTestOption(
        QStringLiteral("inspection-defaults-test"),
        QStringLiteral(
            "With --smoke-test of hole_plate.step and --settings-dir: a new "
            "measurement's tolerance, the default for its type in Preferences (#436); with "
            "--screenshot-window, pictures of both."));
    parser.addOption(inspectionDefaultsTestOption);
    const QCommandLineOption inspectionPickTestOption(
        QStringLiteral("inspection-pick-test"),
        QStringLiteral("With --smoke-test of hole_plate.step: one Pick takes a measurement's "
                       "features click by click, Esc stops it, and the measurement shown is "
                       "drawn in the view as a dimension (#438)."));
    parser.addOption(inspectionPickTestOption);
    const QCommandLineOption inspectionDimensionScreenshotsOption(
        QStringLiteral("inspection-dimension-screenshots"),
        QStringLiteral("With --smoke-test of hole_plate.step: a distance, a diameter, an angle "
                       "and a hole's depth shown on the inspection page, the window saved as "
                       "<prefix>_distance.png, _diameter, _angle and _hole; the open type list "
                       "as <prefix>_types.png."),
        QStringLiteral("prefix"));
    parser.addOption(inspectionDimensionScreenshotsOption);
    const QCommandLineOption inProcessNoBoxTestOption(
        QStringLiteral("in-process-no-box-test"),
        QStringLiteral("With --smoke-test of the sample project: with In-Process on the stock box "
                       "is never drawn, and an operation's in-process stock shows only once it "
                       "is fully computed (#238)."));
    parser.addOption(inProcessNoBoxTestOption);
    const QCommandLineOption turningSpindleTestOption(
        QStringLiteral("turning-spindle-test"),
        QStringLiteral("With --smoke-test of a lathe project: each turning operation's Cutting "
                       "tab has Constant surface speed and the Spindle limit, or with it off the "
                       "Spindle speed linked to the cutting speed it gives, under the cutting "
                       "speed; no other operation shows them (#266, #291)."));
    parser.addOption(turningSpindleTestOption);
    const QCommandLineOption loadLimitTestOption(
        QStringLiteral("load-limit-test"),
        QStringLiteral("With --smoke-test of a project with 3D roughing: Load limit and Largest "
                       "engagement follow each other, the preset's radial depth while unset; no "
                       "Radial depth on the Cutting tab (#440)."));
    parser.addOption(loadLimitTestOption);
    const QCommandLineOption projectVariablesTestOption(
        QStringLiteral("project-variables-test"),
        QStringLiteral("With --smoke-test of the sample project: Enter on a formula with an "
                       "unknown variable asks for its value, and the project's page lists the "
                       "variables (#302); screenshots in <dir> unless it is empty."),
        QStringLiteral("dir"));
    parser.addOption(projectVariablesTestOption);
    const QCommandLineOption setupSheetTestOption(
        QStringLiteral("setup-sheet-test"),
        QStringLiteral("With --smoke-test of the sample project and --settings-dir: the built-in "
                       "setup sheet written to <dir> as a PDF and as HTML (#308)."),
        QStringLiteral("dir"));
    parser.addOption(setupSheetTestOption);
    const QCommandLineOption formulaPlacesTestOption(
        QStringLiteral("formula-places-test"),
        QStringLiteral("With --smoke-test of the vise project: a formula in the model's position, "
                       "an operation's Spin, an open contour's Extend start, Place on machine "
                       "and the workholding dialog (#345); screenshots in <dir> unless it is "
                       "empty."),
        QStringLiteral("dir"));
    parser.addOption(formulaPlacesTestOption);
    const QCommandLineOption inProcessBackgroundTestOption(
        QStringLiteral("in-process-background-test"),
        QStringLiteral("With --smoke-test of the sample project: the in-process stock is computed "
                       "in the background without a click, operation by operation, and the last "
                       "operation's shows at once once complete (#240)."));
    parser.addOption(inProcessBackgroundTestOption);
    const QCommandLineOption geometryRowsTestOption(
        QStringLiteral("geometry-rows-test"),
        QStringLiteral("With --smoke-test of the sample project: the rows selected in an "
                       "operation's geometry list stay highlighted in the view after the click "
                       "(#665)."));
    parser.addOption(geometryRowsTestOption);
    const QCommandLineOption pickExitTestOption(
        QStringLiteral("pick-exit-test"),
        QStringLiteral("With --smoke-test of the sample project: leaving the Geometry tab or "
                       "clicking outside the view ends geometry picking, and the view's selection "
                       "is cleared (#275)."));
    parser.addOption(pickExitTestOption);
    const QCommandLineOption pickWaitsTestOption(
        QStringLiteral("pick-waits-test"),
        QStringLiteral("With --smoke-test of the sample project: with a face selected in the "
                       "view, an inspection feature's Pick, a height's Pick and Geometry Select "
                       "each clear the view's selection and wait for a new pick (#437)."));
    parser.addOption(pickWaitsTestOption);
    const QCommandLineOption treeStockTestOption(
        QStringLiteral("tree-stock-test"),
        QStringLiteral("With --smoke-test of the sample project: the project tree shows how far "
                       "each operation's in-process stock has got and the setup's progress "
                       "(#251); with --screenshot-window, saves each state next to it."));
    parser.addOption(treeStockTestOption);
    const QCommandLineOption modelEyeTestOption(
        QStringLiteral("model-eye-test"),
        QStringLiteral("With --smoke-test of the fixture project: the eye on a model's line hides "
                       "it in the 3D view and shows it again; <step> becomes a stock model (#570); "
                       "with --screenshot-window, saves the window with the fixture hidden."),
        QStringLiteral("step"));
    parser.addOption(modelEyeTestOption);
    const QCommandLineOption treeRenameTestOption(
        QStringLiteral("tree-rename-test"),
        QStringLiteral("With --smoke-test of the sample project: F2 edits a tree item's name in "
                       "its line; Enter or leaving it renames, Esc does not (#322); with "
                       "--screenshot-window, saves the tree with the editor open there."));
    parser.addOption(treeRenameTestOption);
    // #257: each check is in its own file.
    const QCommandLineOption libraryHolderTestOption(
        QStringLiteral("library-holder-test"),
        QStringLiteral("With --smoke-test of the sample project: a project tool takes a holder "
                       "from a tool library (#257)."),
        QStringLiteral("dir"));
    parser.addOption(libraryHolderTestOption);
    const QCommandLineOption editToolTestOption(
        QStringLiteral("edit-tool-test"),
        QStringLiteral("With --smoke-test of the sample project: the button beside an operation's "
                       "Tool list opens the project's tools at its tool and preset (#552)."),
        QStringLiteral("dir"));
    parser.addOption(editToolTestOption);
    const QCommandLineOption copyHoldersTestOption(
        QStringLiteral("copy-holders-test"),
        QStringLiteral("With --smoke-test of the sample project: Copy to Project on a library's "
                       "Holders tab (#257)."),
        QStringLiteral("dir"));
    parser.addOption(copyHoldersTestOption);
    const QCommandLineOption appUpdateTestOption(
        QStringLiteral("app-update-test"),
        QStringLiteral("With --smoke-test of the sample project: updating from the app, with "
                       "releases made and signed in <dir> (#384)."),
        QStringLiteral("dir"));
    parser.addOption(appUpdateTestOption);
    const QCommandLineOption appUpdateRealOption(
        QStringLiteral("app-update-real"),
        QStringLiteral("With --smoke-test, on a machine that is thrown away: install the signed "
                       "installer in <dir> (test-windows-update.ps1)."),
        QStringLiteral("dir"));
    parser.addOption(appUpdateRealOption);
    const QCommandLineOption jawOffsetTestOption(
        QStringLiteral("jaw-offset-test"),
        QStringLiteral("With --smoke-test of the chuck project and --select-setup: a jaw set's "
                       "stock set in past its stop in the workholding dialog (#265); saves the "
                       "dialog to the file."),
        QStringLiteral("png"));
    parser.addOption(jawOffsetTestOption);
    const QCommandLineOption parallelsTestOption(
        QStringLiteral("parallels-test"),
        QStringLiteral("With --smoke-test of the holes project and --workholding-file of a vise: "
                       "parallels set up in the workholding library and chosen in the setup's "
                       "window (#557); saves both and the project to the folder."),
        QStringLiteral("dir"));
    parser.addOption(parallelsTestOption);
    const QCommandLineOption workholdingFileOption(
        QStringLiteral("workholding-file"), QStringLiteral("With --parallels-test: the vise."),
        QStringLiteral("file"));
    parser.addOption(workholdingFileOption);
    const QCommandLineOption softJawsTestOption(
        QStringLiteral("soft-jaws-test"),
        QStringLiteral("With --smoke-test of the holes project: soft jaws for a vise, in the "
                       "workholding library and generated in a setup's window (#558); saves the "
                       "windows and the project to the folder."),
        QStringLiteral("dir"));
    parser.addOption(softJawsTestOption);
    const QCommandLineOption librariesMenuTestOption(
        QStringLiteral("libraries-menu-test"),
        QStringLiteral("With --smoke-test of the sample project: the Libraries menu (#257)."),
        QStringLiteral("dir"));
    parser.addOption(librariesMenuTestOption);
    const QCommandLineOption fileOpenTestOption(
        QStringLiteral("file-open-test"),
        QStringLiteral("With --smoke-test of the sample project: files the system asks the "
                       "running program to open (#590)."),
        QStringLiteral("dir"));
    parser.addOption(fileOpenTestOption);
    const QCommandLineOption unfinishedEditsTestOption(
        QStringLiteral("unfinished-edits-test"),
        QStringLiteral("With --smoke-test of the sample project: leaving the project while a "
                       "sketch or a placement is edited (#601)."),
        QStringLiteral("dir"));
    parser.addOption(unfinishedEditsTestOption);
    const QCommandLineOption helpMenuTestOption(
        QStringLiteral("help-menu-test"),
        QStringLiteral("With --smoke-test of the sample project: Help > Documentation and Report "
                       "a Bug, against the bug form <template> (#384)."),
        QStringLiteral("template"));
    parser.addOption(helpMenuTestOption);
    const QCommandLineOption helpMenuScreenshotOption(
        QStringLiteral("help-menu-screenshot"),
        QStringLiteral("With --help-menu-test: saves the Report a Bug window to <png>."),
        QStringLiteral("png"));
    parser.addOption(helpMenuScreenshotOption);
    // Libraries > Posts (#262): each check in its own file.
    const struct {
        const char* name;
        int (*run)(ocam::gui::MainWindow&, const QString&);
        const char* what;
    } postsChecks[] = {
        {"posts-list-test", &ocam::gui::checkPostsList, "the list's three groups (#262)"},
        {"post-copy-test", &ocam::gui::checkPostCopy, "copying a built-in post (#262)"},
        {"post-rename-test", &ocam::gui::checkPostRename, "renaming a post (#262)"},
        {"post-edit-test", &ocam::gui::checkPostEdit, "editing a post (#262)"},
        {"post-delete-test", &ocam::gui::checkPostDelete, "deleting a post (#262)"},
        {"post-defaults-test", &ocam::gui::checkPostDefaults,
         "your defaults for a post's options (#315)"},
    };
    std::vector<QCommandLineOption> postsCheckOptions;
    for (const auto& c : postsChecks) {
        postsCheckOptions.emplace_back(
            QString::fromLatin1(c.name),
            QStringLiteral("With --smoke-test of the sample project: Libraries > Posts, %1, with "
                           "post and machine libraries in <dir>.")
                .arg(QString::fromLatin1(c.what)),
            QStringLiteral("dir"));
        parser.addOption(postsCheckOptions.back());
    }
    const QCommandLineOption wrappedPickTestOption(
        QStringLiteral("wrapped-pick-test"),
        QStringLiteral("With --smoke-test of the barrel cam project: a click on a groove's rim in "
                       "Closed takes its whole outline around the rotary axis (#274)."));
    parser.addOption(wrappedPickTestOption);
    const QCommandLineOption menuScreenshotOption(
        QStringLiteral("menu-screenshot"),
        QStringLiteral("With --smoke-test and --menu-title: saves that menu of the menu bar, "
                       "opened, to <png>."),
        QStringLiteral("png"));
    parser.addOption(menuScreenshotOption);
    const QCommandLineOption menuTitleOption(QStringLiteral("menu-title"),
                                             QStringLiteral("The menu --menu-screenshot saves."),
                                             QStringLiteral("title"));
    parser.addOption(menuTitleOption);
    const QCommandLineOption postsScreenshotsOption(
        QStringLiteral("posts-screenshots"),
        QStringLiteral("With --smoke-test of the sample project: pictures of Libraries > Posts "
                       "(#262), saved to <dir>."),
        QStringLiteral("dir"));
    parser.addOption(postsScreenshotsOption);
    const QCommandLineOption showStockTestOption(
        QStringLiteral("show-stock-test"),
        QStringLiteral("With --smoke-test of the dome project: View > Show Stock off hides the "
                       "box stock and a stock model imported from <step> above the part, so a "
                       "height pick lands on the part; on shows it again; remembered (#163)."),
        QStringLiteral("step"));
    parser.addOption(showStockTestOption);
    const QCommandLineOption stockTogglesTestOption(
        QStringLiteral("stock-toggles-test"),
        QStringLiteral("With --smoke-test of the dome project: the Stock toggles are Show, "
                       "In-Process, Transparent; Show off draws no stock, the in-process one "
                       "included; Show on brings it back; saves <prefix>_off.png and "
                       "<prefix>_on.png unless <prefix> is empty (#179)."),
        QStringLiteral("prefix"));
    parser.addOption(stockTogglesTestOption);
    const QCommandLineOption toolOrderTestOption(
        QStringLiteral("tool-order-test"),
        QStringLiteral("With --smoke-test of the sample project and --select-setup: add T2 before "
                       "T1, check the project tree and the project tools window list T1 first, "
                       "and that a header click and a new number re-sort the window's list."));
    parser.addOption(toolOrderTestOption);
    const QCommandLineOption isometricSideTestOption(
        QStringLiteral("isometric-side-test"),
        QStringLiteral("With --smoke-test of the rotary project and --select-setup: add a setup on "
                       "a front-right and one on a front-left machine, and check Alt+7, Alt+8, "
                       "the switch between them and a double-click look from each one's side."));
    parser.addOption(isometricSideTestOption);
    const QCommandLineOption turnedOverSimTestOption(
        QStringLiteral("turned-over-sim-test"),
        QStringLiteral("With --smoke-test of the rotary project and --select-setup: simulate a "
                       "facing turned over (A at 180°), press Alt+7 with the machine fixed and "
                       "with the part still, check the machine is upright and the view cube's top "
                       "is its top (#118); save the window to <png>."),
        QStringLiteral("png"));
    parser.addOption(turnedOverSimTestOption);
    const QCommandLineOption flippedWcsSimTestOption(
        QStringLiteral("flipped-wcs-sim-test"),
        QStringLiteral("With --smoke-test of sample_project and --select-setup: turn the setup's "
                       "WCS Z to the model's -Z, simulate its facing and check the machine is "
                       "upright as it opens, and that Machine fixed, showing the machine and "
                       "closing the simulation carry the camera with the view's frame (#152); "
                       "save the window as it opens to <png>."),
        QStringLiteral("png"));
    parser.addOption(flippedWcsSimTestOption);
    const QCommandLineOption toolpathOrientTestOption(
        QStringLiteral("toolpath-orient-test"),
        QStringLiteral(
            "With --smoke-test of the rotary project and --select-setup: a facing and "
            "the same turned over (Tilt 180°); a click on either in the tree never "
            "moves the view, a double-click looks with its tool axis up, editing leaves the "
            "view (#129, #448); save the window to <prefix>_click.png and "
            "<prefix>_double.png."),
        QStringLiteral("prefix"));
    parser.addOption(toolpathOrientTestOption);
    const QCommandLineOption jawsTest(
        QStringLiteral("jaws-test"),
        QStringLiteral("With --smoke-test of the chuck project and --select-setup: give its chuck "
                       "a jaw mount and two jaw sets, and work the setup page's jaw choices; "
                       "print what the project has."));
    parser.addOption(jawsTest);
    const QCommandLineOption workholdingSetupTest(
        QStringLiteral("workholding-setup-test"),
        QStringLiteral("With --smoke-test of the chuck project, --select-setup and "
                       "--workholding-folder <empty dir>: put a changed copy of its chuck in the "
                       "library, and work the workholding dialog: its lists, Update from library, "
                       "a jaw set, Cancel and OK; with --screenshot-window, save the dialog."));
    parser.addOption(workholdingSetupTest);
    const QCommandLineOption workholdingAxisTest(
        QStringLiteral("workholding-axis-test"),
        QStringLiteral("With --smoke-test of the rotary project, --select-setup and "
                       "--workholding-folder holding chuck.ocamhold: put the chuck on the setup, "
                       "face it along WCS +X (a 4th axis's faceplate) and check its pose; with "
                       "--screenshot-window, save the dialog."));
    parser.addOption(workholdingAxisTest);
    const QCommandLineOption fixtureHitsTest(
        QStringLiteral("fixture-hits-test"),
        QStringLiteral("With --smoke-test of the rotary project, --select-setup and "
                       "--workholding-folder holding chuck.ocamhold: put the chuck on the 4th "
                       "axis over the pocket, check the pocket's toolpath keeps its places on "
                       "the chuck (an error in the tree, links in its page) and that a link shows "
                       "the simulation there (DL-0106); with --screenshot-window, save the "
                       "window."));
    parser.addOption(fixtureHitsTest);
    const QCommandLineOption keepWorkholdingTest(
        QStringLiteral("keep-workholding-test"),
        QStringLiteral(
            "With --smoke-test of the vise project: a second setup keeps the first's vise "
            "(\"Workholding: same as source setup\"), then moves it onto a 4th axis; "
            "saves <prefix>_table.png and <prefix>.ocam."),
        QStringLiteral("prefix"));
    parser.addOption(keepWorkholdingTest);
    const QCommandLineOption pageWidthTest(
        QStringLiteral("page-width-test"),
        QStringLiteral("With --smoke-test: every page of the project (setups, operations, models; "
                       "sections open, every tab) fits the Properties dock at the window's "
                       "default size, with no horizontal scroll bar; with a vise, also a second "
                       "setup keeping it. Saves the setup pages in <dir>."),
        QStringLiteral("dir"));
    parser.addOption(pageWidthTest);
    const QCommandLineOption wcsTurnTest(
        QStringLiteral("wcs-turn-test"),
        QStringLiteral("With --smoke-test of the vise project and --select-setup: place the setup "
                       "by its WCS origin, turn the WCS a quarter by an X pick on the part, check "
                       "the vise, the stock and the work on the machine stay where they are, save "
                       "<prefix>_before.png and <prefix>_after.png."),
        QStringLiteral("prefix"));
    parser.addOption(wcsTurnTest);
    const QCommandLineOption workholdingJawsTest(
        QStringLiteral("workholding-jaws-test"),
        QStringLiteral("With --workholding-folder <dir> holding chuck.ocamhold's copy: write a "
                       "chuck with a jaw mount and a jaw set there, read them in the library's "
                       "Jaws section, change it, switch its role back and forth, and save the "
                       "dialog to <file>."),
        QStringLiteral("file"));
    parser.addOption(workholdingJawsTest);
    const QCommandLineOption workholdingTreeTest(
        QStringLiteral("workholding-tree-test"),
        QStringLiteral("With --workholding-folder <dir> holding copies of chuck.ocamhold and "
                       "vise.ocamhold: fill it with chucks and jaw sets, check the library lists "
                       "each set under the chucks it fits and works the same from either place, "
                       "and save the dialog to <file>."),
        QStringLiteral("file"));
    parser.addOption(workholdingTreeTest);
    const QCommandLineOption workholdingUnitsTest(
        QStringLiteral("workholding-units-test"),
        QStringLiteral("With --workholding-folder <dir> holding copies of vise.ocamhold and "
                       "dovetail.ocamhold: check the library shows their lengths in the default "
                       "unit, takes values in either, and changes none by opening."));
    parser.addOption(workholdingUnitsTest);
    const QCommandLineOption wcsPickTest(
        QStringLiteral("wcs-pick-test"),
        QStringLiteral("With --smoke-test and --select-setup: set the setup's WCS origin from a "
                       "picked point, press Pick, click the centre of the 3D view in the top view "
                       "and fail unless the origin is then on a face."));
    parser.addOption(wcsPickTest);
    const QCommandLineOption wcsAxisTest(
        QStringLiteral("wcs-axis-test"),
        QStringLiteral("With --smoke-test and --select-setup: orient the setup by X and Z picks, "
                       "press X's Pick, click the project point <x,y,z> (on an edge) in the top "
                       "view and print the WCS X axis then."),
        QStringLiteral("x,y,z"));
    parser.addOption(wcsAxisTest);
    const QCommandLineOption wcsFlipUnpickedTest(
        QStringLiteral("wcs-flip-unpicked-test"),
        QStringLiteral("With --smoke-test and --select-setup: orient the WCS, then the stock "
                       "axes, by X and Z picks with none made, click Z's Flip and fail unless it "
                       "was enabled, Z and Y reversed and X stayed; click it again and fail "
                       "unless the axes are back (#161)."));
    parser.addOption(wcsFlipUnpickedTest);
    const QCommandLineOption tracePickTest(
        QStringLiteral("trace-pick-test"),
        QStringLiteral("With --smoke-test: add a 2D trace to the first setup, press its geometry's "
                       "Select, click the project points <x,y,z/x,y,z/...> (on edges) one after "
                       "another in the top view, print its edges and chains, save the window to "
                       "<file> when given (--screenshot-window); fail unless they make one open "
                       "chain."),
        QStringLiteral("points"));
    parser.addOption(tracePickTest);
    const QCommandLineOption selectAddsTest(
        QStringLiteral("select-adds-test"),
        QStringLiteral("With --smoke-test: add a 2D trace to the first setup, select the edge at "
                       "the first project point <x,y,z/x,y,z> in the top view, press its "
                       "geometry's Select, then click the first point, the second, empty space, "
                       "the second and the first again; fail unless Select added nothing and "
                       "deselected the edge and each click added or removed one edge, leaving "
                       "nothing selected."),
        QStringLiteral("points"));
    parser.addOption(selectAddsTest);
    const QCommandLineOption openContourTest(
        QStringLiteral("open-contour-test"),
        QStringLiteral("With --smoke-test: add a 2D contour to the first setup, press its "
                       "geometry's Select and the pick bar's Open contour, click the edges at the "
                       "project points <x,y,z/x,y,z/x,y,z> in the top view (the second does not "
                       "join the first) and Finish; fail unless the first and third make one "
                       "open contour, and Single edge then adds the second on its own."),
        QStringLiteral("points"));
    parser.addOption(openContourTest);
    const QCommandLineOption openContourPathTest(
        QStringLiteral("open-contour-path-test"),
        QStringLiteral("With --smoke-test: add a 2D contour to the first setup, press Select and "
                       "Open, click the edges at the project points <a/b/c/d> in the top view: "
                       "a and b apart (the edge between joins them), then c and d (the edges "
                       "that could join them: neither changes the chain, the one closing it is "
                       "refused) and Finish; fail unless one open contour of three edges is "
                       "added (#212)."),
        QStringLiteral("points"));
    parser.addOption(openContourPathTest);
    const QCommandLineOption contourSettingsPlaceTest(
        QStringLiteral("contour-settings-place-test"),
        QStringLiteral("With --smoke-test: add a 2D contour to the first setup, make the edge at "
                       "the project point <x,y,z> (top view) an open contour and open its "
                       "settings; fail unless they open at the 3D view's left edge, inside it, "
                       "not modal, and reopen where they were moved to (#149)."),
        QStringLiteral("point"));
    parser.addOption(contourSettingsPlaceTest);
    const QCommandLineOption geometryTabTest(
        QStringLiteral("geometry-tab-test"),
        QStringLiteral("With --smoke-test: add a 2D contour to the first setup and check its "
                       "Geometry tab's spacing at rest, while picking (clicking the edge at the "
                       "project point <x,y,z> in Open) and with a start point; save the panel "
                       "to <file> and <file>_start.png (#142)."),
        QStringLiteral("x,y,z>:<file"));
    parser.addOption(geometryTabTest);
    const QCommandLineOption holePickTest(
        QStringLiteral("hole-pick-test"),
        QStringLiteral("With --smoke-test: add a drilling operation to the first setup, tick "
                       "\"Select all holes of the same size\" (and \"Only on the same Z level\" "
                       "when <same-z> is 1), press Select, click the hole wall at the project "
                       "point <x,y,z> in a view from +X -Y +Z, print the holes selected, then "
                       "remove the first row of the list; fail unless <n> holes were selected, "
                       "each a row, and one is left out after."),
        QStringLiteral("x,y,z/same-z/n"));
    parser.addOption(holePickTest);
    const QCommandLineOption hoverTest(
        QStringLiteral("hover-test"),
        QStringLiteral("With --select-operation of a 2D contour: pick geometry, hover an edge in "
                       "the top view, save the 3D view to <file>; fail unless the whole outline "
                       "lights up."),
        QStringLiteral("file"));
    parser.addOption(hoverTest);
    const QCommandLineOption screenshotFittings(
        QStringLiteral("screenshot-fittings"),
        QStringLiteral("Save the turret blocks and centres dialog to <file>, exit."),
        QStringLiteral("file"));
    parser.addOption(screenshotFittings);
    const QCommandLineOption fittingName(
        QStringLiteral("fitting"),
        QStringLiteral("With --screenshot-fittings, show the fitting of this name."),
        QStringLiteral("name"));
    parser.addOption(fittingName);
    const QCommandLineOption fittingOnLathe(
        QStringLiteral("fitting-on-lathe"),
        QStringLiteral("With --screenshot-fittings, show the fitting on the generic lathe."));
    parser.addOption(fittingOnLathe);
    const QCommandLineOption fittingsEditTest(
        QStringLiteral("fittings-edit-test"),
        QStringLiteral("Make a fitting from this STEP file in a throwaway library: picks on its "
                       "faces, edges and a vertex, a click on the preview, save and load back. "
                       "Prints each and exits 0 when all hold."),
        QStringLiteral("file"));
    parser.addOption(fittingsEditTest);
    const QCommandLineOption latheBlockFieldsTest(
        QStringLiteral("lathe-block-fields-test"),
        QStringLiteral("A radial milling unit in a block library in <dir>: the block editor's "
                       "Tool shank choices, its driven holder field and its round example tool "
                       "(#278). Saves the dialog to <dir>."),
        QStringLiteral("dir"));
    parser.addOption(latheBlockFieldsTest);
    const QCommandLineOption quietWindows(
        QStringLiteral("quiet-windows"),
        QStringLiteral("With a screenshot option: windows open off the screen and do not take the "
                       "focus, to leave the desktop alone."));
    parser.addOption(quietWindows);
    const QCommandLineOption screenshotHub(QStringLiteral("screenshot-hub"),
                                           QStringLiteral("Save the start hub to <file>, exit."),
                                           QStringLiteral("file"));
    parser.addOption(screenshotHub);
    const QCommandLineOption hubNewerRelease(
        QStringLiteral("hub-newer-release"),
        QStringLiteral("With --screenshot-hub: say that this release is out; exit 12 unless the "
                       "hub shows it and this version's section of CHANGELOG.md."),
        QStringLiteral("version"));
    parser.addOption(hubNewerRelease);
    const QCommandLineOption screenshotMachines(
        QStringLiteral("screenshot-machines"),
        QStringLiteral("Save the machine library dialog to <file>, exit."), QStringLiteral("file"));
    parser.addOption(screenshotMachines);
    const QCommandLineOption machineStands(
        QStringLiteral("machine-stands"),
        QStringLiteral("With --screenshot-machines: choose the machine's Up and Front (such as "
                       "+Y,+Z) and print how the preview stands before and after."),
        QStringLiteral("up,front"));
    parser.addOption(machineStands);
    const QCommandLineOption machineUnit(
        QStringLiteral("machine-unit"),
        QStringLiteral("With --screenshot-machines: choose the machine's unit (mm or in), switch "
                       "to the other and back, and print whether the machine stayed the same "
                       "and what the fields show."),
        QStringLiteral("mm|in"));
    parser.addOption(machineUnit);
    const QCommandLineOption machineContinuous(
        QStringLiteral("machine-continuous"),
        QStringLiteral("With --screenshot-machines: untick a rotary axis's Continuous, tick it "
                       "again, and print its limits and the machine after each (exit 7 unless "
                       "they come and go)."),
        QStringLiteral("axis"));
    parser.addOption(machineContinuous);
    const QCommandLineOption machineAddAxis(
        QStringLiteral("machine-add-axis"),
        QStringLiteral("With --screenshot-machines: add an axis, name it <axis>, choose inches and "
                       "print its limits (exit 7 unless a rotary axis's are -120 and 120 degrees, "
                       "shown and saved, and only A, B and C can be continuous)."),
        QStringLiteral("axis"));
    parser.addOption(machineAddAxis);
    const QCommandLineOption screenshotWorkholding(
        QStringLiteral("screenshot-workholding"),
        QStringLiteral("Save the workholding library dialog to <file>, exit."),
        QStringLiteral("file"));
    parser.addOption(screenshotWorkholding);
    const QCommandLineOption workholdingFolder(
        QStringLiteral("workholding-folder"),
        QStringLiteral("Use <dir> as the workholding library for this run."),
        QStringLiteral("dir"));
    parser.addOption(workholdingFolder);
    const QCommandLineOption workholdingStep(
        QStringLiteral("workholding-step"),
        QStringLiteral("With --screenshot-workholding, make a new template of the bodies of the "
                       "STEP <file> in the editor and pick a datum on its first part."),
        QStringLiteral("file"));
    parser.addOption(workholdingStep);
    const QCommandLineOption screenshotWizard(
        QStringLiteral("screenshot-wizard"),
        QStringLiteral("Set up the bodies of --workholding-step in the setup wizard: three "
                       "bodies as a self-centring vise (its first jaw on -Y, its second on +Y), "
                       "four as a 3-jaw chuck (a body with a bore, the first jaw on +X), five as "
                       "a self-centring vise whose first jaw is two bodies and a riser to remove "
                       "(merged and removed in the wizard first); close it on a trial stock, save "
                       "the wizard to <file>, finish, exit."),
        QStringLiteral("file"));
    parser.addOption(screenshotWizard);
    const QCommandLineOption workholdingUpTest(
        QStringLiteral("workholding-up-test"),
        QStringLiteral("Set up the Y-up self-centring vise of --workholding-step in the wizard "
                       "(its up must be the model's +Y), save it to --workholding-folder with up "
                       "+X, check the editor's warning, save the editor to <file>, then use the "
                       "jaw tops' direction and pick up on the jaw tops (<file>_picked.png)."),
        QStringLiteral("file"));
    parser.addOption(workholdingUpTest);
    const QCommandLineOption machineId(
        QStringLiteral("machine"),
        QStringLiteral("With --screenshot-machines, select the machine <id>."),
        QStringLiteral("id"));
    parser.addOption(machineId);
    const QCommandLineOption jog(
        QStringLiteral("jog"),
        QStringLiteral("With --screenshot-machines, put a preview axis at a value (A=30)."),
        QStringLiteral("axis=value"));
    parser.addOption(jog);
    const QCommandLineOption showModel(
        QStringLiteral("show-model"),
        QStringLiteral("With --screenshot-machines, scroll the editor to the machine model."));
    parser.addOption(showModel);
    const QCommandLineOption showAxes(
        QStringLiteral("show-axes"),
        QStringLiteral("With --screenshot-machines, scroll the editor to the axes."));
    parser.addOption(showAxes);
    const QCommandLineOption selectPart(
        QStringLiteral("select-part"),
        QStringLiteral("With --screenshot-machines, select the part <name>."),
        QStringLiteral("name"));
    parser.addOption(selectPart);
    const QCommandLineOption isolatePart(
        QStringLiteral("isolate"),
        QStringLiteral("With --select-part, show only the selected part in the preview."));
    parser.addOption(isolatePart);
    const QCommandLineOption pickPreview(
        QStringLiteral("pick-preview"),
        QStringLiteral("With --screenshot-machines, click the preview's centre and print the "
                       "part selected (fails unless it is --select-part's)."));
    parser.addOption(pickPreview);
    const QCommandLineOption pickAxis(
        QStringLiteral("pick-axis"),
        QStringLiteral("With --screenshot-machines, pick rotary axis <axis> on the round face at "
                       "a machine-zero point and print the result."),
        QStringLiteral("axis@x,y,z"));
    parser.addOption(pickAxis);
    const QCommandLineOption pickGauge(
        QStringLiteral("pick-gauge"),
        QStringLiteral("With --screenshot-machines, pick the spindle gauge point: a round face of "
                       "the spindle at the first machine-zero point, the seat face at the second."),
        QStringLiteral("x,y,z;x,y,z"));
    parser.addOption(pickGauge);
    const QCommandLineOption maximized(
        QStringLiteral("maximized"),
        QStringLiteral("With --screenshot-machines, show the dialog maximized."));
    parser.addOption(maximized);
    const QCommandLineOption panelSweep(
        QStringLiteral("panel-sweep"),
        QStringLiteral("With --smoke-test, resize the Properties dock through a range of widths "
                       "and fail when the page is wider than the dock at any of them, saving "
                       "a screenshot of each such width to <folder>."),
        QStringLiteral("folder"));
    parser.addOption(panelSweep);
    const QCommandLineOption screenshotPartsImport(
        QStringLiteral("screenshot-parts-import"),
        QStringLiteral("Save the machine parts import dialog for <file> (the positional argument) "
                       "to <png>, exit."),
        QStringLiteral("png"));
    parser.addOption(screenshotPartsImport);
    const QCommandLineOption mergeLevel(
        QStringLiteral("merge-level"),
        QStringLiteral("With --screenshot-parts-import, merge at assembly level <n>."),
        QStringLiteral("n"));
    parser.addOption(mergeLevel);
    const QCommandLineOption screenshotPreferences(
        QStringLiteral("screenshot-preferences"),
        QStringLiteral("Save the preferences dialog to <file>, exit."), QStringLiteral("file"));
    parser.addOption(screenshotPreferences);
    const QCommandLineOption preferencesPage(
        QStringLiteral("preferences-page"),
        QStringLiteral("With --screenshot-preferences, show page <n> (0-based)."),
        QStringLiteral("n"));
    parser.addOption(preferencesPage);
    const QCommandLineOption preferencesType(
        QStringLiteral("preferences-type"),
        QStringLiteral("With --screenshot-preferences, show the defaults of operation <type>."),
        QStringLiteral("type"));
    parser.addOption(preferencesType);
    const QCommandLineOption settingsDir(
        QStringLiteral("settings-dir"),
        QStringLiteral("Keep the settings in <dir> (INI files) instead of the user's."),
        QStringLiteral("dir"));
    parser.addOption(settingsDir);
    const QCommandLineOption listCommands(
        QStringLiteral("list-commands"),
        QStringLiteral("Print the commands with their shortcuts, one per line, and exit."));
    parser.addOption(listCommands);
    const QCommandLineOption pressShortcut(
        QStringLiteral("press-shortcut"),
        QStringLiteral("Press <key> three times, print the toolpath display after each, exit."),
        QStringLiteral("key"));
    parser.addOption(pressShortcut);
    const QCommandLineOption runCommand(
        QStringLiteral("run-command"),
        QStringLiteral("With --smoke-test, run command <id> before taking screenshots."),
        QStringLiteral("id"));
    parser.addOption(runCommand);
    parser.addOption(screenshotTools);
    const QCommandLineOption checkHolderEditor(
        QStringLiteral("check-holder-editor"),
        QStringLiteral("Drive the holder editor's widgets, check the result, then exit"),
        QStringLiteral("dir"));
    parser.addOption(checkHolderEditor);
    const QCommandLineOption checkToolFolders(
        QStringLiteral("check-tool-folders"),
        QStringLiteral("Drive the tool library window's Import and folders, check the result, "
                       "then exit. With files, import those and save screenshots instead."),
        QStringLiteral("dir"));
    parser.addOption(checkToolFolders);
    const QCommandLineOption checkToolTypes(
        QStringLiteral("check-tool-types"),
        QStringLiteral("Pick from the tool library's lists of tool types, check the result, then "
                       "exit"),
        QStringLiteral("dir"));
    parser.addOption(checkToolTypes);
    const QCommandLineOption checkUnitFields(
        QStringLiteral("check-unit-fields"),
        QStringLiteral("Type values with units into fields, check how they read, then exit"));
    parser.addOption(checkUnitFields);
    const QCommandLineOption checkOperationDefaultsOption(
        QStringLiteral("check-operation-defaults"),
        QStringLiteral("Migrate operation defaults an earlier version saved, check them, then exit "
                       "(needs --settings-dir)"));
    parser.addOption(checkOperationDefaultsOption);
    const QCommandLineOption checkFormulaFields(
        QStringLiteral("check-formula-fields"),
        QStringLiteral("Type formulas and numbers into a field with a formula, check what it "
                       "shows and sets, then exit"));
    parser.addOption(checkFormulaFields);
    parser.addPositionalArgument(QStringLiteral("file"),
                                 QStringLiteral("Project (.ocam) or STEP file."));
    parser.process(app);
    const QStringList files = parser.positionalArguments();
    // --sim-look: three numbers, not all zero, checked before anything is simulated.
    ocam::Vec3 simLookFrom = ocam::Vec3::Zero();
    if (parser.isSet(simLook)) {
        const QStringList parts = parser.value(simLook).split(QLatin1Char(','));
        bool valid = parts.size() == 3;
        for (int k = 0; valid && k < 3; ++k) {
            simLookFrom[k] = parts[k].trimmed().toDouble(&valid);
        }
        if (!valid || !simLookFrom.allFinite() || simLookFrom.norm() < 1e-12) {
            std::fprintf(stderr,
                         "--sim-look needs a direction as three numbers, not all zero (x,y,z): "
                         "got '%s'\n",
                         parser.value(simLook).toUtf8().constData());
            return 2;
        }
    }
    // It sets and removes the inspection tolerances: never in the user's own settings.
    if (parser.isSet(inspectionDefaultsTestOption) && !parser.isSet(settingsDir)) {
        std::fprintf(stderr, "--inspection-defaults-test needs --settings-dir\n");
        return 2;
    }
    // It sets and removes the setup sheet library folder: never in the user's own settings.
    if (parser.isSet(setupSheetTestOption) && !parser.isSet(settingsDir)) {
        std::fprintf(stderr, "--setup-sheet-test needs --settings-dir\n");
        return 2;
    }
    for (decltype(postsCheckOptions.size()) i = 0; i < postsCheckOptions.size(); ++i) {
        // It writes and removes your defaults kept in the settings: never in the user's own.
        if (QLatin1String(postsChecks[i].name) == QLatin1String("post-defaults-test") &&
            parser.isSet(postsCheckOptions[i]) && !parser.isSet(settingsDir)) {
            std::fprintf(stderr, "--post-defaults-test needs --settings-dir\n");
            return 2;
        }
        if (parser.isSet(postsCheckOptions[i]) && parser.isSet(settingsDir)) {
            // The start moves defaults kept in the settings into the post library: for every
            // posts check, one in the check's folder, whatever the settings folder holds.
            const QString posts = QDir(parser.value(postsCheckOptions[i]))
                                      .absoluteFilePath(QStringLiteral("startup-posts"));
            QDir().mkpath(posts);
            QSettings::setDefaultFormat(QSettings::IniFormat);
            QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                               parser.value(settingsDir));
            QSettings().setValue(QStringLiteral("postLibraryFolder"), posts);
        }
    }
    ocam::gui::AppOptions appOptions;
    if (parser.isSet(settingsDir)) {
        appOptions.settingsDir = parser.value(settingsDir);
    }
    if (parser.isSet(colorScheme)) {
        const QString value = parser.value(colorScheme);
        appOptions.colorScheme = value == QLatin1String("dark") ? ocam::gui::ColorSchemeChoice::Dark
                                 : value == QLatin1String("light")
                                     ? ocam::gui::ColorSchemeChoice::Light
                                     : ocam::gui::ColorSchemeChoice::System;
    }
    ocam::gui::configureApplication(app, appOptions);
    if (parser.isSet(expectDark)) {
        // The theme took: the interface is dark (or light) as chosen.
        const bool dark = ocam::gui::darkInterface();
        std::printf("interface: %s\n", dark ? "dark" : "light");
        return dark == (parser.value(expectDark) == QLatin1String("dark")) ? 0 : 13;
    }

    if (parser.isSet(checkHolderEditor)) {
        return ocam::gui::checkHolderEditor(parser.value(checkHolderEditor));
    }
    if (parser.isSet(checkToolFolders)) {
        return ocam::gui::checkToolFolders(parser.value(checkToolFolders), files);
    }
    if (parser.isSet(checkToolTypes)) {
        return ocam::gui::checkToolTypes(parser.value(checkToolTypes));
    }
    if (parser.isSet(checkOperationDefaultsOption)) {
        if (!parser.isSet(settingsDir)) {
            std::fprintf(stderr, "--check-operation-defaults needs --settings-dir\n");
            return 2;
        }
        return ocam::gui::checkOperationDefaults(parser.value(screenshot));
    }
    if (parser.isSet(checkUnitFields)) {
        return ocam::gui::checkUnitFields();
    }
    if (parser.isSet(checkFormulaFields)) {
        return ocam::gui::checkFormulaFields();
    }
    if (parser.isSet(screenshotTools)) {
        if (files.isEmpty()) {
            std::fprintf(stderr, "--screenshot-tools requires a tool library file\n");
            return 2;
        }
        try {
            const auto lib = ocam::tooling::loadToolLibrary(
                std::filesystem::path(files.front().toStdU16String()));
            ocam::gui::ToolLibraryDialog dialog(lib,
                                                ocam::gui::ToolLibraryDialog::Mode::LibraryFile);
            if (parser.value(newTool) == QStringLiteral("solid_boring_bar")) {
                dialog.addSolidBoringBar();
            } else if (parser.isSet(newTool)) {
                const auto type = ocam::tooling::parseToolType(parser.value(newTool).toStdString());
                if (!type) {
                    std::fprintf(stderr, "unknown tool type\n");
                    return 2;
                }
                dialog.addTool(*type);
            }
            if (parser.isSet(toolSearch) || parser.isSet(toolTypeFilter) ||
                parser.isSet(toolDiameter)) {
                ocam::tooling::ToolFilter filter;
                filter.text = parser.value(toolSearch).toStdString();
                const std::string id = parser.value(toolTypeFilter).toStdString();
                if (id == "milling") {
                    filter.family = ocam::tooling::ToolFamily::Milling;
                } else if (id == "hole_making") {
                    filter.family = ocam::tooling::ToolFamily::HoleMaking;
                } else if (id == "turning") {
                    filter.family = ocam::tooling::ToolFamily::Turning;
                } else if (id == "probing") {
                    filter.family = ocam::tooling::ToolFamily::Probing;
                } else if (!id.empty()) {
                    filter.type = ocam::tooling::parseToolType(id);
                    if (!filter.type) {
                        std::fprintf(stderr, "unknown tool type\n");
                        return 2;
                    }
                }
                const QStringList range = parser.value(toolDiameter).split(QLatin1Char(':'));
                filter.minDiameter = range.value(0).toDouble();
                filter.maxDiameter = range.value(1).toDouble();
                dialog.setToolFilter(filter);
            }
            if (parser.isSet(selectTool) && !ToolLibraryDialogProbe(dialog).selectToolNumber(
                                                parser.value(selectTool).toInt())) {
                std::fprintf(stderr, "no tool %s shown\n", qPrintable(parser.value(selectTool)));
                return 2;
            }
            if (parser.value(newTurningHolder) == QStringLiteral("plain")) {
                dialog.addTurningStick(false);
            } else if (parser.isSet(newTurningHolder)) {
                dialog.addTurningHolder(parser.value(newTurningHolder) == QStringLiteral("boring"));
            }
            if (parser.isSet(showHolders)) {
                ToolLibraryDialogProbe(dialog).showHolderTab();
            }
            if (parser.isSet(screenshotPresets) && !lib.tools.empty()) {
                ocam::gui::CuttingPresetDialog presets(lib.tools.front(), 0);
                presets.show();
                QTimer::singleShot(500, &app, [&] {
                    QApplication::exit(presets.grab().save(parser.value(screenshotPresets)) ? 0
                                                                                            : 4);
                });
                if (QApplication::exec() != 0) {
                    return 4;
                }
            }
            dialog.show();
            QTimer::singleShot(500, &app, [&] {
                if (parser.isSet(pressEnter)) {
                    auto* name = dialog.findChild<QLineEdit*>(QStringLiteral("toolName"));
                    const std::size_t before = dialog.library().tools.size();
                    if (name) {
                        name->setFocus();
                        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                        QApplication::sendEvent(name, &enter);
                    }
                    if (!name || dialog.library().tools.size() != before) {
                        std::fprintf(stderr, "Enter in the tool's name changed the tool list\n");
                        QApplication::exit(5);
                        return;
                    }
                }
                QApplication::exit(dialog.grab().save(parser.value(screenshotTools)) ? 0 : 4);
            });
            return QApplication::exec();
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }

    if (parser.isSet(screenshotToolLibraries)) {
        if (files.isEmpty()) {
            std::fprintf(stderr, "--screenshot-tool-libraries requires a tool library file\n");
            return 2;
        }
        try {
            std::vector<std::filesystem::path> paths;
            for (const QString& file : files) {
                paths.emplace_back(file.toStdU16String());
                ocam::gui::ToolLibraries::add(paths.back());
            }
            ocam::gui::ToolLibraries::setDefaultFile(paths.front());
            // The open project's tools: the first three of the library shown.
            ocam::tooling::ToolLibrary project = ocam::tooling::loadToolLibrary(paths.front());
            if (project.tools.size() > 3) {
                project.tools.resize(3);
            }
            ocam::gui::ToolLibrariesDialog::ProjectHooks hooks;
            hooks.tools = [&project] {
                return project;
            };
            hooks.apply = [&project](const ocam::tooling::ToolLibrary& edited) {
                project = edited;
                return true;
            };
            hooks.copy = [](const std::vector<ocam::tooling::Tool>&,
                            const std::vector<ocam::tooling::Holder>&,
                            const std::optional<ocam::Uuid>&) {
            };
            ocam::gui::ToolLibrariesDialog dialog(hooks);
            dialog.selectLibrary(paths.front());
            auto* editor = dialog.findChild<ocam::gui::ToolLibraryDialog*>();
            if (!editor) {
                std::fprintf(stderr, "the window shows no library\n");
                return 3;
            }
            if (parser.value(newTool) == QStringLiteral("solid_boring_bar")) {
                editor->addSolidBoringBar();
            } else if (parser.isSet(newTool)) {
                const auto type = ocam::tooling::parseToolType(parser.value(newTool).toStdString());
                if (!type) {
                    std::fprintf(stderr, "unknown tool type\n");
                    return 2;
                }
                editor->addTool(*type);
            }
            if (parser.isSet(selectTool) && !ToolLibraryDialogProbe(*editor).selectToolNumber(
                                                parser.value(selectTool).toInt())) {
                std::fprintf(stderr, "no tool %s shown\n", qPrintable(parser.value(selectTool)));
                return 2;
            }
            if (parser.isSet(showHolders)) {
                ToolLibraryDialogProbe(*editor).showHolderTab();
            }
            dialog.show();
            if (parser.isSet(selectFolder)) {
                // As a click on the folder's row in the list of libraries does.
                auto* list = dialog.findChild<QTreeWidget*>(QStringLiteral("toolLibraryList"));
                // Only under the library shown: another library's row would replace the editor.
                const QString shownKey = list && list->currentItem()
                                             ? list->currentItem()->data(0, Qt::UserRole).toString()
                                             : QString();
                QTreeWidgetItem* row = nullptr;
                for (QTreeWidgetItemIterator it(list); list && *it; ++it) {
                    if ((*it)->parent() && (*it)->data(0, Qt::UserRole).toString() == shownKey &&
                        (*it)->data(0, Qt::UserRole + 1).toString() == parser.value(selectFolder)) {
                        row = *it;
                        break;
                    }
                }
                if (!row) {
                    std::fprintf(stderr, "no row for the folder\n");
                    return 2;
                }
                list->setCurrentItem(row);
            }
            QTreeWidgetItem* shownNote = nullptr;
            ocam::Uuid shownTool; // the tool of the note shown
            if (parser.isSet(importToolFiles)) {
                editor->importAndReport(parser.values(importToolFiles));
                auto* notes = dialog.findChild<QTreeWidget*>(QStringLiteral("importReportNotes"));
                for (QTreeWidgetItemIterator it(notes); notes && *it; ++it) {
                    if (parser.isSet(showNote) && (*it)->parent() &&
                        (*it)->text(0).contains(parser.value(showNote))) {
                        shownNote = *it;
                        break;
                    }
                }
                if (!notes || (parser.isSet(showNote) && !shownNote)) {
                    std::fprintf(stderr, "no such note in the import report\n");
                    return 2;
                }
                if (shownNote) {
                    if (auto* report = dialog.findChild<ocam::gui::ImportReportDialog*>()) {
                        shownTool =
                            ocam::gui::test::ImportReportDialogProbe(*report).toolOf(shownNote);
                    }
                    notes->setCurrentItem(shownNote);
                    emit notes->itemActivated(shownNote, 0); // as a double-click does
                }
            }
            QTimer::singleShot(500, &app, [&] {
                auto* list = dialog.findChild<QTreeWidget*>(QStringLiteral("toolLibraryList"));
                if (shownNote && (shownTool.isNil() ||
                                  ToolLibraryDialogProbe(*editor).currentToolId() != shownTool)) {
                    std::fprintf(stderr, "the note's tool is not shown\n");
                    QApplication::exit(5);
                    return;
                }
                auto* report = dialog.findChild<QDialog*>(QStringLiteral("importReport"));
                if (parser.isSet(screenshotImportReport) &&
                    !(report && report->grab().save(parser.value(screenshotImportReport)))) {
                    QApplication::exit(4);
                    return;
                }
                if (parser.isSet(selectFolder) &&
                    (editor->currentFolder() != parser.value(selectFolder) ||
                     !list->currentItem() ||
                     list->currentItem()->data(0, Qt::UserRole + 1).toString() !=
                         parser.value(selectFolder))) {
                    std::fprintf(stderr, "the folder's tools are not shown\n");
                    QApplication::exit(5);
                    return;
                }
                QApplication::exit(dialog.grab().save(parser.value(screenshotToolLibraries)) ? 0
                                                                                             : 4);
            });
            return QApplication::exec();
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }

    if (parser.isSet(screenshotHolderImport)) {
        if (files.isEmpty()) {
            std::fprintf(stderr, "--screenshot-holder-import requires a STEP file\n");
            return 2;
        }
        try {
            ocam::gui::HolderImportDialog dialog(
                ocam::cad::Model::importStep(std::filesystem::path(files.front().toStdU16String())),
                QFileInfo(files.front()).completeBaseName());
            dialog.show();
            QTimer::singleShot(500, &app, [&] {
                QApplication::exit(dialog.grab().save(parser.value(screenshotHolderImport)) ? 0
                                                                                            : 4);
            });
            return QApplication::exec();
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }

    if (parser.isSet(workholdingFolder)) {
        setLibraryFolder(QStringLiteral("workholdingLibraryFolder"),
                         parser.value(workholdingFolder));
    }
    if (parser.isSet(fittingsFolder)) {
        setLibraryFolder(QStringLiteral("fittingLibraryFolder"), parser.value(fittingsFolder));
    }
    if (parser.isSet(workholdingEditorKind)) {
        if (!parser.isSet(workholdingStep)) {
            std::fprintf(stderr, "--workholding-editor-test needs --workholding-step\n");
            return 2;
        }
        try {
            return workholdingEditorTest(app, parser.value(workholdingStep),
                                         parser.value(workholdingEditorKind));
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }
    if (parser.isSet(wizardDovetail)) {
        if (!parser.isSet(workholdingStep)) {
            std::fprintf(stderr, "--wizard-dovetail-test needs --workholding-step\n");
            return 2;
        }
        try {
            return wizardDovetailTest(app, parser.value(workholdingStep),
                                      parser.value(wizardDovetail));
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }
    if (parser.isSet(screenshotWizard)) {
        if (!parser.isSet(workholdingStep)) {
            std::fprintf(stderr, "--screenshot-wizard needs --workholding-step\n");
            return 2;
        }
        try {
            ocam::CancelToken cancel;
            ocam::NullProgress progress;
            ocam::document::WorkholdingPackage start;
            start.workholding.name = "Wizard test";
            std::map<std::string, ocam::cad::Model> models;
            std::vector<std::string> names;
            for (auto& body : ocam::cad::importStepAssembly(
                     std::filesystem::path(parser.value(workholdingStep).toStdU16String()), cancel,
                     progress)) {
                const ocam::document::WorkholdingPart part =
                    ocam::document::addWorkholdingPart(start, body.name, body.model);
                models.emplace(part.sha256,
                               ocam::cad::Model::importStepData(start.files.at(part.sha256),
                                                                body.name, cancel, progress));
                names.push_back(body.name);
            }
            const bool chuck = names.size() == 4;
            const bool extras = names.size() == 5;
            if (names.size() != 3 && !chuck && !extras) {
                std::fprintf(stderr, "expected a base and two jaws, or a chuck and three jaws\n");
                return 3;
            }
            ocam::gui::WorkholdingWizard wizard(start, models);
            wizard.show();
            if (extras) {
                // Leave the riser out and make the first jaw's two bodies one part.
                if (!WorkholdingWizardProbe(wizard).removePart(names[4]) ||
                    !WorkholdingWizardProbe(wizard).mergeParts({names[1], names[2]})) {
                    std::fprintf(stderr, "removing or merging parts failed\n");
                    return 8;
                }
                names = WorkholdingWizardProbe(wizard).partNames();
                if (names.size() != 3 ||
                    WorkholdingWizardProbe(wizard).partModel(names[1])->info().solids != 2) {
                    std::fprintf(stderr, "the parts are not a base and two jaws\n");
                    return 8;
                }
            }
            // The face of part `i` whose normal is `n` (exact geometry).
            auto face = [&](std::size_t i, const ocam::Vec3& n) {
                const auto& m = *WorkholdingWizardProbe(wizard).partModel(names[i]);
                for (int f = 1; f <= ocam::cad::subShapeCount(m, ocam::cad::SubShapeType::Face);
                     ++f) {
                    const auto g = ocam::cad::datumGeometry(m, ocam::cad::SubShapeType::Face, f);
                    if (g.shape == ocam::cad::DatumGeometry::Shape::Plane &&
                        g.direction.isApprox(n, 1e-6)) {
                        return f;
                    }
                }
                return 0;
            };
            // The smallest round face of part `i` (a chuck body's bore).
            auto bore = [&](std::size_t i) {
                const auto& m = *WorkholdingWizardProbe(wizard).partModel(names[i]);
                int best = 0;
                double radius = 1e300;
                for (int f = 1; f <= ocam::cad::subShapeCount(m, ocam::cad::SubShapeType::Face);
                     ++f) {
                    const auto g = ocam::cad::subShapeGeometry(m, ocam::cad::SubShapeType::Face, f);
                    if (g.kind == ocam::cad::SubShapeGeometry::Kind::Cylinder &&
                        g.radius < radius) {
                        best = f;
                        radius = g.radius;
                    }
                }
                return best;
            };
            bool ok = true;
            auto clickFace = [&](std::size_t i, int f) {
                ok = ok &&
                     WorkholdingWizardProbe(wizard).clickShape(names[i],
                                                               ocam::cad::SubShapeType::Face, f) &&
                     wizard.next();
            };
            if (chuck) {
                wizard.setType(ocam::document::FixtureType::Chuck);
                ok = wizard.next(); // the kind
                for (std::size_t i = 1; i < 4; ++i) {
                    ok = ok && WorkholdingWizardProbe(wizard).clickPart(names[i]);
                }
                ok = ok && wizard.next();
                clickFace(0, bore(0));                       // the spindle axis
                clickFace(1, face(1, -ocam::Vec3::UnitX())); // the first jaw's gripping face
                clickFace(1, face(1, ocam::Vec3::UnitZ()));  // the jaw front
            } else {
                wizard.setType(ocam::document::FixtureType::SelfCentringVise);
                ok = wizard.next(); // the kind
                ok = ok && WorkholdingWizardProbe(wizard).clickPart(names[1]) &&
                     wizard.next(); // first jaw
                ok = ok && WorkholdingWizardProbe(wizard).clickPart(names[2]) &&
                     wizard.next(); // second jaw
                clickFace(1, face(1, ocam::Vec3::UnitY()));
                clickFace(2, face(2, -ocam::Vec3::UnitY()));
                clickFace(2, face(2, ocam::Vec3::UnitZ()));
            }
            ok = ok && wizard.next(); // what it stands on: the bottom centre
            if (!ok) {
                std::fprintf(stderr, "the wizard stopped at '%s': %s\n",
                             WorkholdingWizardProbe(wizard).stepTitle().toUtf8().constData(),
                             WorkholdingWizardProbe(wizard).problemText().toUtf8().constData());
                return 5;
            }
            WorkholdingWizardProbe(wizard).setTrialStock(chuck ? ocam::Vec3(32, 32, 80)
                                                               : ocam::Vec3(70, 80, 30));
            int code = 0;
            QTimer::singleShot(500, &app, [&] {
                code =
                    WorkholdingWizardProbe(wizard).snapshot().save(parser.value(screenshotWizard))
                        ? 0
                        : 4;
                if (code == 0 && !wizard.finish()) {
                    std::fprintf(stderr, "finish failed: %s\n",
                                 WorkholdingWizardProbe(wizard).problemText().toUtf8().constData());
                    code = 6;
                }
                const auto& w = wizard.result().workholding;
                if (code == 0 &&
                    (w.members.size() != (chuck ? 3u : 2u) || w.members[1].linkedTo.empty() ||
                     w.parts.size() != (chuck ? 4u : 3u) ||
                     wizard.result().files.size() != w.parts.size())) {
                    std::fprintf(stderr, "the jaws are not linked, or the parts are wrong\n");
                    code = 7;
                }
                QApplication::exit(code);
            });
            QApplication::exec();
            return code;
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }
    if (parser.isSet(workholdingUpTest)) {
        namespace doc = ocam::document;
        using ocam::Vec3;
        if (!parser.isSet(workholdingFolder) || !parser.isSet(workholdingStep)) {
            // It empties the library folder: never the user's.
            std::fprintf(stderr, "--workholding-up-test needs --workholding-folder and "
                                 "--workholding-step\n");
            return 2;
        }
        try {
            ocam::CancelToken cancel;
            ocam::NullProgress progress;
            doc::WorkholdingPackage start;
            start.workholding.name = "Y-up vise";
            std::map<std::string, ocam::cad::Model> models;
            std::vector<std::string> names;
            for (auto& body : ocam::cad::importStepAssembly(
                     std::filesystem::path(parser.value(workholdingStep).toStdU16String()), cancel,
                     progress)) {
                const doc::WorkholdingPart part =
                    doc::addWorkholdingPart(start, body.name, body.model);
                models.emplace(part.sha256,
                               ocam::cad::Model::importStepData(start.files.at(part.sha256),
                                                                body.name, cancel, progress));
                names.push_back(body.name);
            }
            if (names.size() != 3) {
                std::fprintf(stderr, "expected a base and two jaws\n");
                return 3;
            }
            int failed = 0;
            const auto check = [&](const char* what, bool ok) {
                std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
                failed += ok ? 0 : 1;
            };
            // The face of a part whose outward normal is `n` (exact geometry).
            auto face = [&](const ocam::cad::Model& m, const Vec3& n) {
                for (int f = 1; f <= ocam::cad::subShapeCount(m, ocam::cad::SubShapeType::Face);
                     ++f) {
                    const auto g = ocam::cad::datumGeometry(m, ocam::cad::SubShapeType::Face, f);
                    if (g.shape == ocam::cad::DatumGeometry::Shape::Plane &&
                        g.direction.isApprox(n, 1e-6)) {
                        return f;
                    }
                }
                return 0;
            };
            doc::WorkholdingPackage built;
            {
                ocam::gui::WorkholdingWizard wizard(start, models);
                wizard.show();
                wizard.setType(doc::FixtureType::SelfCentringVise);
                bool ok = wizard.next();
                ok = ok && WorkholdingWizardProbe(wizard).clickPart(names[1]) && wizard.next();
                ok = ok && WorkholdingWizardProbe(wizard).clickPart(names[2]) && wizard.next();
                auto click = [&](std::size_t i, const Vec3& n) {
                    ok = ok &&
                         WorkholdingWizardProbe(wizard).clickShape(
                             names[i], ocam::cad::SubShapeType::Face,
                             face(*WorkholdingWizardProbe(wizard).partModel(names[i]), n)) &&
                         wizard.next();
                };
                click(1, -Vec3::UnitZ()); // the first jaw's clamping face
                click(2, Vec3::UnitZ());  // the second jaw's
                click(2, Vec3::UnitY());  // the jaw tops: the model's +Y
                ok = ok && wizard.next() && wizard.finish();
                if (!ok) {
                    std::fprintf(stderr, "the wizard stopped at '%s': %s\n",
                                 WorkholdingWizardProbe(wizard).stepTitle().toUtf8().constData(),
                                 WorkholdingWizardProbe(wizard).problemText().toUtf8().constData());
                    return 5;
                }
                built = wizard.result();
            }
            check("the wizard's up is the jaw tops' direction, the model's +Y",
                  built.workholding.up.isApprox(Vec3::UnitY(), 1e-9) &&
                      !doc::upMismatch(built.workholding));
            // Saved upright on screen but with up +X, as the user had it.
            built.workholding.up = Vec3::UnitX();
            std::filesystem::remove_all(ocam::gui::WorkholdingLibrary::folder());
            std::filesystem::create_directories(ocam::gui::WorkholdingLibrary::folder());
            ocam::gui::WorkholdingLibrary::save(built);
            ocam::gui::WorkholdingLibraryDialog dialog;
            dialog.show();
            dialog.selectTemplate(built.workholding.id);
            QApplication::processEvents();
            const QString warning = WorkholdingLibraryDialogProbe(dialog).upWarningText();
            std::printf("warning: %s\n", warning.toUtf8().constData());
            check("up +X is warned about against the jaw tops (+Y)",
                  warning.contains(QStringLiteral("Model +X")) &&
                      warning.contains(QStringLiteral("Model +Y")));
            auto* up = dialog.findChild<QComboBox*>(QStringLiteral("workholdingUp"));
            check("the up field reads as the model's axis",
                  up && up->currentText() == QStringLiteral("Model +X") && up->isVisible());
            const QString png = parser.value(workholdingUpTest);
            int code = 0;
            QTimer::singleShot(500, &app, [&] {
                // The warning and the sideways arrow.
                const bool saved = WorkholdingLibraryDialogProbe(dialog).snapshot().save(png);
                check("use the jaw tops' direction",
                      dialog.useSeatUp() &&
                          dialog.editedPackage().workholding.up.isApprox(Vec3::UnitY(), 1e-9) &&
                          WorkholdingLibraryDialogProbe(dialog).upWarningText().isEmpty());
                if (up) {
                    up->setCurrentIndex(0); // +X again, by hand
                }
                check("the warning is back for +X",
                      !WorkholdingLibraryDialogProbe(dialog).upWarningText().isEmpty());
                const auto& jaw = built.workholding.parts[2];
                const QString note = WorkholdingLibraryDialogProbe(dialog).pickUp(
                    jaw.name, ocam::cad::SubShapeType::Face,
                    face(models.at(jaw.sha256), Vec3::UnitY()));
                std::printf("picked: %s\n", note.toUtf8().constData());
                check("picking the jaw-top face sets the model's +Y",
                      dialog.editedPackage().workholding.up.isApprox(Vec3::UnitY(), 1e-9) &&
                          WorkholdingLibraryDialogProbe(dialog).upWarningText().isEmpty());
                QString picked = png;
                picked.replace(QStringLiteral(".png"), QStringLiteral("_picked.png"));
                QTimer::singleShot(300, &app, [&, saved, picked] {
                    const bool savedPicked =
                        WorkholdingLibraryDialogProbe(dialog).snapshot().save(picked);
                    if (failed == 0 && saved && savedPicked) {
                        std::printf("workholding up test: all ok\n");
                    }
                    std::fflush(stdout);
                    code = failed == 0 && saved && savedPicked ? 0 : 6;
                    QApplication::exit(code);
                });
            });
            QApplication::exec();
            return code;
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }
    if (parser.isSet(workholdingUnitsTest)) {
        try {
            return ocam::gui::checkWorkholdingUnits(
                std::filesystem::path(parser.value(workholdingFolder).toStdU16String()));
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }
    if (parser.isSet(workholdingTreeTest)) {
        try {
            return ocam::gui::checkWorkholdingTree(
                std::filesystem::path(parser.value(workholdingFolder).toStdU16String()),
                parser.value(workholdingTreeTest));
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }
    if (parser.isSet(workholdingJawsTest)) {
        namespace doc = ocam::document;
        try {
            const std::filesystem::path folder(parser.value(workholdingFolder).toStdU16String());
            doc::WorkholdingPackage chuck = doc::loadWorkholdingFile(folder / "chuck.ocamhold");
            const auto [hard, soft] = testJawSets(chuck.workholding);
            doc::saveWorkholdingFile(folder / "chuck.ocamhold", chuck);
            doc::WorkholdingPackage jaws;
            jaws.workholding = hard;
            jaws.files = {*chuck.files.find(hard.parts.front().sha256)};
            doc::saveWorkholdingFile(folder / "jaws.ocamhold", jaws);
            jaws.workholding = soft;
            doc::saveWorkholdingFile(folder / "soft-jaws.ocamhold", jaws);
            ocam::gui::WorkholdingLibraryDialog dialog;
            dialog.show();
            dialog.showAdvanced(true);
            int failed = 0;
            const auto check = [&](const char* what, bool ok) {
                std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
                failed += ok ? 0 : 1;
            };
            // The seat field moves between the chuck's rows and the jaw set's: each holds at most
            // one "Jaw seat" label, in its layout, the field is in one of them, and no label is
            // left over outside a layout (a form row taken out leaked, its label kept).
            auto* seat = dialog.findChild<QComboBox*>(QStringLiteral("workholdingJawSeat"));
            const auto seatLabelsOk = [&] {
                std::map<QWidget*, int> perContainer;
                bool stray = false;
                for (QLabel* label : dialog.findChildren<QLabel*>()) {
                    if (label->text() != QStringLiteral("Jaw seat")) {
                        continue;
                    }
                    QWidget* container = label->parentWidget();
                    if (container && container->layout() &&
                        container->layout()->indexOf(label) >= 0) {
                        ++perContainer[container];
                    } else {
                        stray = true;
                    }
                }
                const bool once = std::all_of(perContainer.begin(), perContainer.end(),
                                              [](const auto& c) { return c.second == 1; });
                bool seated = false;
                for (QWidget* w = seat; w && !seated; w = w->parentWidget()) {
                    seated = perContainer.count(w) == 1;
                }
                return !stray && once && seated;
            };
            check("jaw seat labels in place for the first template", seatLabelsOk());
            dialog.selectTemplate(hard.id);
            QApplication::processEvents();
            check("jaw seat labels in place for a jaw set", seatLabelsOk());
            check("jaw set read and given back",
                  dialog.editedPackage().workholding.jawSet == hard.jawSet);
            // Its two options: the second shown, then a third added from it.
            auto* options = dialog.findChild<QComboBox*>(QStringLiteral("workholdingJawOption"));
            if (options && options->count() == 2) {
                options->setCurrentIndex(1);
                QApplication::processEvents();
            }
            check("second option shown, both given back",
                  dialog.editedPackage().workholding.jawSet == hard.jawSet);
            if (auto* add =
                    dialog.findChild<QPushButton*>(QStringLiteral("workholdingJawAddOption"))) {
                add->click();
                QApplication::processEvents();
            }
            const auto added = dialog.editedPackage().workholding.jawSet;
            check("an option added as a copy of the shown one",
                  added && added->options.size() == 3 &&
                      added->options[2].inward == hard.jawSet->options[1].inward &&
                      added->options[2].steps == hard.jawSet->options[1].steps);
            // Leaving it asks whether to save the change: Discard, as a user would.
            QTimer::singleShot(200, &app, [] {
                if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                    if (QAbstractButton* discard = box->button(QMessageBox::Discard)) {
                        std::printf("asked to save the change: Discard\n");
                        discard->click();
                    }
                }
            });
            dialog.selectTemplate(soft.id);
            QApplication::processEvents();
            auto* kind = dialog.findChild<QComboBox*>(QStringLiteral("workholdingJawKind"));
            check("soft jaw set read as soft",
                  kind && kind->currentIndex() == 1 &&
                      dialog.editedPackage().workholding.jawSet == soft.jawSet);
            dialog.selectTemplate(chuck.workholding.id);
            QApplication::processEvents();
            const doc::WorkholdingTemplate edited = dialog.editedPackage().workholding;
            check("jaw mount read and given back", edited.jawMount == chuck.workholding.jawMount);
            check("jaw seat labels in place for a chuck again", seatLabelsOk());
            bool tops = edited.parts.size() == chuck.workholding.parts.size();
            for (std::size_t i = 0; tops && i < edited.parts.size(); ++i) {
                tops = edited.parts[i].topJaw == chuck.workholding.parts[i].topJaw;
            }
            check("top jaws kept", tops);
            if (auto* list = dialog.findChild<QListWidget*>(QStringLiteral("workholdingTopJaws"));
                list && list->count() > 1) {
                list->item(1)->setCheckState(Qt::Unchecked);
            }
            check("a top jaw unticked", !dialog.editedPackage().workholding.parts[1].topJaw);
            // The role switched by hand, chuck to jaw set and back, a few times.
            if (auto* role = dialog.findChild<QComboBox*>(QStringLiteral("workholdingJawRole"))) {
                for (int i = 0; i < 3; ++i) {
                    role->setCurrentIndex(2);
                    QApplication::processEvents();
                    role->setCurrentIndex(1);
                    QApplication::processEvents();
                }
                check("jaw seat labels in place after switching the role",
                      role->currentIndex() == 1 && seatLabelsOk());
                // The Jaws section in the saved picture.
                for (QWidget* w = role; w; w = w->parentWidget()) {
                    if (auto* area = qobject_cast<QScrollArea*>(w)) {
                        area->verticalScrollBar()->setValue(
                            role->mapTo(area->widget(), QPoint(0, 0)).y() - 60);
                        break;
                    }
                }
            } else {
                check("role field found", false);
            }
            std::fflush(stdout);
            QTimer::singleShot(500, &app, [&] {
                const bool saved = WorkholdingLibraryDialogProbe(dialog).snapshot().save(
                    parser.value(workholdingJawsTest));
                QApplication::exit(failed == 0 && saved ? 0 : 6);
            });
            return QApplication::exec();
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }
    if (parser.isSet(screenshotWorkholding)) {
        ocam::gui::WorkholdingLibraryDialog dialog;
        dialog.show();
        if (parser.isSet(workholdingStep)) {
            // Every body of the file a part, as the import would give them, and a datum picked.
            try {
                ocam::CancelToken cancel;
                ocam::NullProgress progress;
                std::vector<ocam::document::SolidPart> parts;
                for (auto& body : ocam::cad::importStepAssembly(
                         std::filesystem::path(parser.value(workholdingStep).toStdU16String()),
                         cancel, progress)) {
                    parts.push_back({body.name, body.model, body.colour});
                }
                if (parts.empty()) {
                    std::fprintf(stderr, "no bodies\n");
                    return 3;
                }
                const std::string first = parts.front().name;
                WorkholdingLibraryDialogProbe(dialog).newFromParts("From STEP", std::move(parts));
                if (WorkholdingLibraryDialogProbe(dialog)
                        .pickDatum(first, ocam::cad::SubShapeType::Face, 1)
                        .empty()) {
                    std::fprintf(stderr, "no datum picked\n");
                    return 5;
                }
            } catch (const ocam::Error& e) {
                std::fprintf(stderr, "%s\n", e.what());
                return 3;
            }
        }
        QTimer::singleShot(500, &app, [&] {
            QApplication::exit(WorkholdingLibraryDialogProbe(dialog).snapshot().save(
                                   parser.value(screenshotWorkholding))
                                   ? 0
                                   : 4);
        });
        return QApplication::exec();
    }

    if (parser.isSet(screenshotPartsImport)) {
        if (parser.positionalArguments().isEmpty()) {
            std::fprintf(stderr, "--screenshot-parts-import requires a STEP or STL file\n");
            return 2;
        }
        try {
            ocam::CancelToken cancel;
            ocam::NullProgress progress;
            auto parts = ocam::document::readMachinePartFile(
                std::filesystem::path(parser.positionalArguments().front().toStdU16String()), 1.0,
                cancel, progress);
            ocam::gui::MachinePartsImportDialog dialog(std::move(parts));
            if (parser.isSet(mergeLevel)) {
                MachinePartsImportDialogProbe(dialog).setLevel(parser.value(mergeLevel).toInt());
            }
            dialog.show();
            QTimer::singleShot(500, &app, [&] {
                QApplication::exit(dialog.grab().save(parser.value(screenshotPartsImport)) ? 0 : 4);
            });
            return QApplication::exec();
        } catch (const ocam::Error& e) {
            std::fprintf(stderr, "%s\n", e.what());
            return 3;
        }
    }

    const auto keepAside = [&](QWidget& widget) {
        if (parser.isSet(quietWindows)) {
            widget.setAttribute(Qt::WA_ShowWithoutActivating);
            widget.move(-20000, -20000);
        }
    };
    // Opens the setup's turret window as a user does: the setup page's turret section, then its
    // Turret setup... button (with --quiet-windows, off the screen). Null if it did not open.
    const auto openTurretWindow = [&](QWidget& main) -> ocam::gui::TurretWindow* {
        if (auto* head = main.findChild<QToolButton*>(QStringLiteral("sectionHead_turret"))) {
            if (!head->isChecked()) {
                head->click();
            }
            QApplication::processEvents();
        }
        auto* turret = main.findChild<ocam::gui::TurretWindow*>();
        auto* open = main.findChild<QPushButton*>(QStringLiteral("setupTurretWindow"));
        if (!turret || !open) {
            return nullptr;
        }
        if (!turret->isVisible()) {
            keepAside(*turret);
        }
        open->click();
        for (int i = 0; i < 20; ++i) {
            QApplication::processEvents();
            QThread::msleep(5);
        }
        return turret->isVisible() ? turret : nullptr;
    };
    if (parser.isSet(screenshotFittings)) {
        ocam::gui::LatheFittingsDialog dialog;
        keepAside(dialog);
        dialog.show();
        if (parser.isSet(fittingName) && !dialog.selectByName(parser.value(fittingName))) {
            std::fprintf(stderr, "no such fitting\n");
            return 3;
        }
        if (parser.isSet(fittingOnLathe)) {
            if (auto* on = dialog.findChild<QCheckBox*>(QStringLiteral("fittingOnLathe"))) {
                on->setChecked(true);
            }
        }
        for (int i = 0; i < 50; ++i) {
            QApplication::processEvents();
            QThread::msleep(10);
        }
        return LatheFittingsDialogProbe(dialog).snapshot().save(parser.value(screenshotFittings))
                   ? 0
                   : 4;
    }
    if (parser.isSet(showBuiltinsTest)) {
        // Every dialog listing OxCAM's built-in examples next to the user's own: one Show
        // built-ins box, off at first; ticked, they are listed; one opened on a built-in ticks it.
        // Its own libraries, in throwaway folders (the test has a settings folder of its own).
        namespace doc = ocam::document;
        const QTemporaryDir machines;
        const QTemporaryDir fittings;
        const QTemporaryDir posts;
        {
            QSettings settings;
            settings.setValue(QStringLiteral("machineLibraryFolder"), machines.path());
            settings.setValue(QStringLiteral("postLibraryFolder"), posts.path());
        }
        setLibraryFolder(QStringLiteral("fittingLibraryFolder"), fittings.path());
        const ocam::machine::Machine* example = ocam::machine::builtinMachines().front();
        ocam::machine::Machine mine = *example;
        mine.id = "my-test-machine";
        mine.name = "My machine (test)";
        ocam::gui::MachineLibrary::save(mine);
        doc::FittingPackage block = doc::builtinFittings().front();
        block.builtin = false;
        block.fitting.id = ocam::Uuid::generate();
        block.fitting.name = "My block (test)";
        doc::saveFitting(std::filesystem::path(fittings.path().toStdU16String()), block);

        int failed = 0;
        const auto check = [&](const char* what, bool ok) {
            std::printf("%s: %s\n", what, ok ? "ok" : "WRONG");
            std::fflush(stdout);
            failed += ok ? 0 : 1;
        };
        const auto settle = [] {
            for (int i = 0; i < 5; ++i) {
                QApplication::processEvents();
            }
        };
        const auto shown = [](QListWidget* list) {
            QStringList rows;
            for (int i = 0; list && i < list->count(); ++i) {
                if (!list->item(i)->isHidden()) {
                    rows << list->item(i)->text();
                }
            }
            return rows;
        };
        const auto box = [](QWidget& dialog) {
            return dialog.findChild<QCheckBox*>(QStringLiteral("showBuiltins"));
        };
        {
            ocam::gui::MachineLibraryDialog dialog;
            keepAside(dialog);
            dialog.show();
            settle();
            auto* list = dialog.findChild<QListWidget*>(QStringLiteral("machineList"));
            std::printf("machines: %s\n", shown(list).join(QStringLiteral(" | ")).toUtf8().data());
            check("machines: the user's own only, the box off",
                  box(dialog) && !box(dialog)->isChecked() &&
                      shown(list) == QStringList{QStringLiteral("My machine (test)")} &&
                      list->currentItem() &&
                      list->currentItem()->text() == QStringLiteral("My machine (test)"));
            box(dialog)->click();
            settle();
            check("machines: ticked, the built-ins too",
                  shown(list).size() ==
                      static_cast<qsizetype>(ocam::machine::builtinMachines().size() + 1));
            box(dialog)->click();
            settle();
            check("machines: unticked, the user's own again", shown(list).size() == 1 &&
                                                                  list->currentItem() &&
                                                                  !list->currentItem()->isHidden());
            dialog.selectMachine(example->id);
            settle();
            check(
                "machines: opened on a built-in, it is shown",
                box(dialog)->isChecked() && list->currentItem() &&
                    list->currentItem()->text().startsWith(QString::fromStdString(example->name)));
        }
        {
            ocam::gui::LatheFittingsDialog dialog;
            keepAside(dialog);
            dialog.show();
            settle();
            auto* list = dialog.findChild<QListWidget*>(QStringLiteral("fittingList"));
            std::printf("fittings: %s\n", shown(list).join(QStringLiteral(" | ")).toUtf8().data());
            check("fittings: the user's own only, the box off",
                  box(dialog) && !box(dialog)->isChecked() &&
                      shown(list) == QStringList{QStringLiteral("My block (test)")} &&
                      dialog.current() && dialog.current()->name == "My block (test)");
            box(dialog)->click();
            settle();
            check("fittings: ticked, the built-ins too",
                  shown(list).size() == static_cast<qsizetype>(doc::builtinFittings().size() + 1));
            box(dialog)->click();
            settle();
            const QString builtinName =
                QString::fromStdString(doc::builtinFittings().front().fitting.name);
            check("fittings: opened on a built-in, it is shown",
                  shown(list).size() == 1 && dialog.selectByName(builtinName) &&
                      box(dialog)->isChecked() && dialog.current() &&
                      QString::fromStdString(dialog.current()->name) == builtinName);
        }
        {
            const doc::Document project = doc::Document::open(
                std::filesystem::path(parser.value(showBuiltinsTest).toStdU16String()));
            ocam::gui::PostProcessDialog dialog(project.project(),
                                                project.project().setups.front().id,
                                                ocam::gui::PostProcessDialog::Mode::Configure);
            keepAside(dialog);
            dialog.show();
            settle();
            auto* choice = dialog.findChild<QComboBox*>(QStringLiteral("postChoice"));
            const auto items = [&] {
                QStringList all;
                for (int i = 0; choice && i < choice->count(); ++i) {
                    // Entries, not the separators and headings between their groups.
                    if (!choice->itemText(i).isEmpty() && !ocam::gui::isListHeading(choice, i)) {
                        all << choice->itemText(i);
                    }
                }
                return all;
            };
            std::printf("posts: %s\n", items().join(QStringLiteral(" | ")).toUtf8().data());
            const qsizetype hidden = items().size();
            check("posts: the machine's default and adding a file, the box off",
                  box(dialog) && !box(dialog)->isChecked() && hidden == 2 &&
                      items().front().startsWith(QStringLiteral("Machine default")));
            box(dialog)->click();
            settle();
            std::printf("posts shown: %s\n", items().join(QStringLiteral(" | ")).toUtf8().data());
            check("posts: ticked, the built-ins too",
                  items().size() > hidden && choice->currentIndex() == 0);
            // A built-in chosen stays listed when the box is unticked.
            choice->setCurrentIndex(choice->findText(items().at(1)));
            settle();
            const QString chosen = choice->currentText();
            box(dialog)->click();
            settle();
            check("posts: a built-in chosen stays listed",
                  choice->currentText() == chosen && items().size() == hidden + 1);
            if (parser.isSet(screenshotWindow)) {
                box(dialog)->click();
                settle();
                dialog.grab().save(parser.value(screenshotWindow));
            }
        }
        std::printf("show built-ins test: %s\n", failed == 0 ? "all ok" : "WRONG");
        std::fflush(stdout);
        setLibraryFolder(QStringLiteral("fittingLibraryFolder"), {});
        return failed == 0 ? 0 : 6;
    }
    if (parser.isSet(latheBlockFieldsTest)) {
        return ocam::gui::checkLatheBlockFields(parser.value(latheBlockFieldsTest),
                                                [&](QWidget& w) { keepAside(w); });
    }
    if (parser.isSet(fittingsEditTest)) {
        namespace cad = ocam::cad;
        using Kind = cad::SubShapeGeometry::Kind;
        const QTemporaryDir folder;
        setLibraryFolder(QStringLiteral("fittingLibraryFolder"), folder.path());
        const std::filesystem::path file(parser.value(fittingsEditTest).toStdU16String());
        const cad::Model model = cad::Model::importStep(file);
        ocam::gui::LatheFittingsDialog dialog;
        keepAside(dialog);
        dialog.show();
        dialog.addFromFile(file);
        const ocam::document::LatheFitting* f = dialog.current();
        if (!f || f->sha256.empty()) {
            std::fprintf(stderr, "new: no fitting from the file\n");
            return 3;
        }
        std::printf("new: %s\n", f->name.c_str());

        int failed = 0;
        const auto check = [&](const char* what, bool held,
                               const ocam::document::FittingPoint& at) {
            std::printf("%s: %s at %.3f %.3f %.3f dir %.3f %.3f %.3f (%s)\n", what,
                        held ? "ok" : "WRONG", at.point.x(), at.point.y(), at.point.z(),
                        at.direction.x(), at.direction.y(), at.direction.z(), at.on.c_str());
            failed += held ? 0 : 1;
        };
        const auto same = [](const ocam::Vec3& a, const ocam::Vec3& b) {
            return (a - b).norm() < 1e-6;
        };
        const auto firstOf = [&](cad::SubShapeType type, Kind kind) {
            for (int i = 1; i <= cad::subShapeCount(model, type); ++i) {
                if (cad::subShapeGeometry(model, type, i).kind == kind) {
                    return i;
                }
            }
            return 0;
        };

        const int flat = firstOf(cad::SubShapeType::Face, Kind::Plane);
        const cad::SubShapeGeometry plane =
            cad::subShapeGeometry(model, cad::SubShapeType::Face, flat);
        dialog.pickAt(true, static_cast<int>(cad::SubShapeType::Face), flat);
        check("seat on a face",
              same(f->seat.point, plane.point) && same(f->seat.direction, -plane.direction),
              f->seat);
        dialog.pickAt(false, static_cast<int>(cad::SubShapeType::Face), flat);
        check("mount on a face",
              same(f->mount.point, plane.point) && same(f->mount.direction, plane.direction),
              f->mount);

        // An axis has no sense: it goes away from the middle of the fitting.
        const ocam::geom3d::Aabb3 box = model.info().bounds;
        const auto outwards = [&](const ocam::document::FittingPoint& at) {
            return at.direction.dot(at.point - 0.5 * (box.min + box.max)) >= 0.0;
        };
        const int round = firstOf(cad::SubShapeType::Edge, Kind::Circle);
        if (round > 0) {
            const cad::SubShapeGeometry circle =
                cad::subShapeGeometry(model, cad::SubShapeType::Edge, round);
            dialog.pickAt(false, static_cast<int>(cad::SubShapeType::Edge), round);
            check("mount on a circular edge",
                  same(f->mount.point, circle.point) && outwards(f->mount) &&
                      std::abs(f->mount.direction.dot(circle.direction)) > 1.0 - 1e-6,
                  f->mount);
        } else {
            std::printf("mount on a circular edge: no such edge in this model\n");
        }
        // A round face (the bore): the centre of an end, not its middle. With no click, the end
        // away from the fitting's middle; with one, the end nearest it.
        const int bore = firstOf(cad::SubShapeType::Face, Kind::Cylinder);
        if (bore > 0) {
            const cad::SubShapeGeometry g =
                cad::subShapeGeometry(model, cad::SubShapeType::Face, bore);
            dialog.pickAt(false, static_cast<int>(cad::SubShapeType::Face), bore);
            check("mount on a round face, at its outer end",
                  (same(f->mount.point, g.axisStart) || same(f->mount.point, g.axisEnd)) &&
                      outwards(f->mount) && !same(g.axisStart, g.axisEnd),
                  f->mount);
            const ocam::Vec3 outer = f->mount.point;
            const ocam::Vec3 other = same(outer, g.axisStart) ? g.axisEnd : g.axisStart;
            dialog.pickAt(false, static_cast<int>(cad::SubShapeType::Face), bore,
                          other + 0.1 * (outer - other));
            check("mount on a round face, at the end clicked near", same(f->mount.point, other),
                  f->mount);
        } else {
            std::printf("mount on a round face: no such face in this model\n");
        }
        // A vertex says where, and leaves the direction.
        const ocam::Vec3 kept = f->seat.direction;
        const cad::SubShapeGeometry vertex =
            cad::subShapeGeometry(model, cad::SubShapeType::Vertex, 1);
        dialog.pickAt(true, static_cast<int>(cad::SubShapeType::Vertex), 1);
        check("seat on a vertex",
              same(f->seat.point, vertex.point) && same(f->seat.direction, kept), f->seat);

        // A real click: the button, then the mouse on the preview, whatever is at its middle.
        auto* pick = dialog.findChild<QPushButton*>(QStringLiteral("fittingPickSeat"));
        auto* view = dialog.findChild<ocam::gui::OcctView*>();
        const auto settle = [] {
            for (int i = 0; i < 50; ++i) {
                QApplication::processEvents();
                QThread::msleep(10);
            }
        };
        settle();
        if (!pick || !view) {
            std::fprintf(stderr, "click: no button or preview\n");
            return 3;
        }
        pick->click();
        const QPointF middle(view->width() / 2.0, view->height() / 2.0);
        const QPointF global = view->mapToGlobal(middle);
        QMouseEvent move(QEvent::MouseMove, middle, global, Qt::NoButton, Qt::NoButton,
                         Qt::NoModifier);
        QApplication::sendEvent(view, &move);
        settle();
        QMouseEvent press(QEvent::MouseButtonPress, middle, global, Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QApplication::sendEvent(view, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, middle, global, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view, &release);
        settle();
        // The button lets go when a click has reached the fitting.
        check("seat by a click", !pick->isChecked() && !same(f->seat.point, vertex.point), f->seat);

        // Picking is on the fitting alone: it leaves the view on a lathe.
        auto* onLathe = dialog.findChild<QCheckBox*>(QStringLiteral("fittingOnLathe"));
        if (!onLathe) {
            std::fprintf(stderr, "lathe view: no check box\n");
            return 3;
        }
        onLathe->setChecked(true);
        settle();
        pick->click();
        const bool leftLathe = !onLathe->isChecked();
        pick->click(); // and stop picking
        std::printf("picking leaves the lathe view: %s\n", leftLathe ? "ok" : "WRONG");
        failed += leftLathe ? 0 : 1;

        // What it takes and how it mounts, through the fields.
        auto* mountType = dialog.findChild<QComboBox*>(QStringLiteral("fittingMountType"));
        auto* takes = dialog.findChild<QComboBox*>(QStringLiteral("fittingTakes"));
        auto* shankStated = dialog.findChild<QCheckBox*>(QStringLiteral("fittingShankStated"));
        if (!mountType || !takes || !shankStated) {
            std::fprintf(stderr, "takes: no fields\n");
            return 3;
        }
        mountType->setEditText(QStringLiteral("  VDI   40 "));
        takes->setCurrentIndex(2);
        takes->activated(2);
        shankStated->setChecked(true);
        settle();
        const bool fields = f->mountType == "VDI 40" &&
                            f->takes == ocam::document::LatheFitting::Takes::Both &&
                            f->squareShank.has_value() && !f->roundBar.has_value();
        std::printf("takes both, square stated, mounts by '%s': %s\n", f->mountType.c_str(),
                    fields ? "ok" : "WRONG");
        failed += fields ? 0 : 1;

        QString why;
        const bool saved = dialog.saveCurrent(&why);
        const std::vector<ocam::document::FittingPackage> back =
            ocam::gui::LatheFittingLibrary::load();
        const auto found = std::find_if(back.begin(), back.end(),
                                        [&](const auto& one) { return one.fitting.id == f->id; });
        const bool held =
            saved && found != back.end() && same(found->fitting.seat.point, f->seat.point) &&
            same(found->fitting.seat.direction, f->seat.direction) &&
            same(found->fitting.mount.point, f->mount.point) &&
            same(found->fitting.mount.direction, f->mount.direction) &&
            found->fitting.mountType == f->mountType && found->fitting.takes == f->takes &&
            found->fitting.squareShank == f->squareShank && found->fitting.roundBar == f->roundBar;
        std::printf("saved and loaded back: %s %s\n", held ? "ok" : "WRONG",
                    why.toUtf8().constData());
        failed += held ? 0 : 1;
        std::fflush(stdout);
        setLibraryFolder(QStringLiteral("fittingLibraryFolder"), {});
        return failed == 0 ? 0 : 4;
    }
    if (parser.isSet(screenshotHub) || parser.isSet(screenshotMachines)) {
        std::unique_ptr<QDialog> dialog;
        ocam::gui::MachineLibraryDialog* machines = nullptr;
        QString target;
        if (parser.isSet(screenshotHub)) {
            auto hub = std::make_unique<ocam::gui::StartHub>();
            if (parser.isSet(hubNewerRelease)) {
                const QString version = parser.value(hubNewerRelease);
                hub->showNewerRelease(
                    {version,
                     QStringLiteral("https://github.com/just-push-it/OxCAM/releases/tag/v%1")
                         .arg(version)});
            }
            dialog = std::move(hub);
            target = parser.value(screenshotHub);
        } else {
            auto library = std::make_unique<ocam::gui::MachineLibraryDialog>();
            library->selectMachine(parser.isSet(machineId)
                                       ? parser.value(machineId).toStdString()
                                       : std::string("generic-5axis-trunnion-ac"));
            machines = library.get();
            dialog = std::move(library);
            target = parser.value(screenshotMachines);
        }
        if (machines && parser.isSet(maximized)) {
            dialog->showMaximized();
        } else {
            dialog->show();
        }
        QTimer::singleShot(800, &app, [&] {
            if (machines) {
                if (parser.isSet(showModel)) {
                    MachineLibraryDialogProbe(*machines).showModelSection();
                }
                if (parser.isSet(showAxes)) {
                    MachineLibraryDialogProbe(*machines).showAxesSection();
                }
                for (const QString& j : parser.values(jog)) {
                    const QStringList kv = j.split(QLatin1Char('='));
                    if (kv.size() == 2) {
                        MachineLibraryDialogProbe(*machines).jogPreview(
                            kv[0].trimmed().toUpper().toStdString(), kv[1].toDouble());
                    }
                }
            }
            if (machines && parser.isSet(selectPart)) {
                MachineLibraryDialogProbe(*machines).selectPartByName(
                    parser.value(selectPart).toStdString());
                if (parser.isSet(isolatePart)) {
                    machines->isolateSelected();
                }
            }
            QTimer::singleShot(300, &app, [&] {
                int code = 0;
                if (machines && parser.isSet(pickGauge)) {
                    const QStringList points = parser.value(pickGauge).split(QLatin1Char(';'));
                    auto point = [&](int i) {
                        const QStringList xyz = points.value(i).split(QLatin1Char(','));
                        return ocam::Vec3(xyz.value(0).toDouble(), xyz.value(1).toDouble(),
                                          xyz.value(2).toDouble());
                    };
                    const std::string result =
                        MachineLibraryDialogProbe(*machines).pickGaugeAt(point(0), point(1));
                    std::printf("gauge pick: %s\n", result.c_str());
                    std::fflush(stdout);
                }
                if (machines && parser.isSet(pickAxis)) {
                    const QStringList spec = parser.value(pickAxis).split(QLatin1Char('@'));
                    const QStringList xyz = spec.value(1).split(QLatin1Char(','));
                    const std::string result = MachineLibraryDialogProbe(*machines).pickAxisAt(
                        spec.value(0).trimmed().toUpper().toStdString(),
                        ocam::Vec3(xyz.value(0).toDouble(), xyz.value(1).toDouble(),
                                   xyz.value(2).toDouble()));
                    std::printf("axis pick: %s\n", result.c_str());
                    std::fflush(stdout);
                }
                if (machines && parser.isSet(machineStands)) {
                    const QStringList sides = parser.value(machineStands).split(QLatin1Char(','));
                    std::printf("before: %s\n",
                                MachineLibraryDialogProbe(*machines).standingReport().c_str());
                    MachineLibraryDialogProbe(*machines).chooseStanding(sides.value(0),
                                                                        sides.value(1));
                    std::printf("after: %s\n",
                                MachineLibraryDialogProbe(*machines).standingReport().c_str());
                    std::fflush(stdout);
                }
                if (machines && parser.isSet(machineUnit)) {
                    MachineLibraryDialogProbe probe(*machines);
                    const std::string report = probe.chooseUnit(parser.value(machineUnit));
                    std::printf("%s\n", report.c_str());
                    std::fflush(stdout);
                    if (report.find("machine unchanged: yes") == std::string::npos) {
                        code = 6;
                    }
                }
                if (machines && parser.isSet(machineContinuous)) {
                    const std::string report =
                        MachineLibraryDialogProbe(*machines).toggleContinuous(
                            parser.value(machineContinuous));
                    std::printf("%s\n", report.c_str());
                    std::fflush(stdout);
                    const std::string expected =
                        "before: min \"\", max \"\", continuous yes; unticked: min \"-180\" "
                        "editable, max \"180\" editable, continuous no; ticked: min \"\", max "
                        "\"\", continuous yes";
                    if (report != expected) {
                        code = 7;
                    }
                }
                if (machines && parser.isSet(machineAddAxis)) {
                    const QString axis = parser.value(machineAddAxis);
                    const std::string report =
                        MachineLibraryDialogProbe(*machines).addAxisInInches(axis);
                    std::printf("%s\n", report.c_str());
                    std::fflush(stdout);
                    const bool continuable = axis == QStringLiteral("A") ||
                                             axis == QStringLiteral("B") ||
                                             axis == QStringLiteral("C");
                    const std::string expected =
                        QStringLiteral("%1: min \"-120\", max \"120\", continuous box %2; saved "
                                       "-120 120")
                            .arg(axis, continuable ? QStringLiteral("yes") : QStringLiteral("no"))
                            .toStdString();
                    if (report != expected) {
                        code = 7;
                    }
                }
                if (machines && parser.isSet(pickPreview)) {
                    const QSize size = MachineLibraryDialogProbe(*machines).previewSize();
                    const std::string picked = MachineLibraryDialogProbe(*machines).pickPreview(
                        QPoint(size.width() / 2, size.height() / 2));
                    std::printf("picked: %s\n", picked.c_str());
                    std::fflush(stdout);
                    if (picked.empty() || (parser.isSet(selectPart) &&
                                           picked != parser.value(selectPart).toStdString())) {
                        code = 5;
                    }
                }
                if (!machines && parser.isSet(hubNewerRelease) &&
                    !startHubShows(*dialog, parser.value(hubNewerRelease))) {
                    code = 12;
                }
                const QImage image = machines ? MachineLibraryDialogProbe(*machines).snapshot()
                                              : dialog->grab().toImage();
                QApplication::exit(image.save(target) ? code : 4);
            });
        });
        return QApplication::exec();
    }

    ocam::gui::MainWindow window;
    if (parser.isSet(listCommands)) {
        for (const ocam::gui::Command& c : window.commands().commands()) {
            std::printf("%s\t%s\n", c.id.toUtf8().constData(),
                        QKeySequence::listToString(window.commands().shortcutsOf(c),
                                                   QKeySequence::PortableText)
                            .toUtf8()
                            .constData());
        }
        return 0;
    }
    if (parser.isSet(pressShortcut)) {
        // Presses a key three times as the window's shortcuts take it, printing the toolpath
        // display after each press (a key the toolpath modes share steps through them).
        const QKeySequence key =
            QKeySequence::fromString(parser.value(pressShortcut), QKeySequence::PortableText);
        for (int press = 0; press < 3; ++press) {
            bool pressed = false;
            for (QAction* a : window.actions()) {
                if (a->shortcuts().contains(key) && a->isEnabled()) {
                    a->trigger();
                    pressed = true;
                    break;
                }
            }
            if (!pressed) {
                std::fprintf(stderr, "no action takes the key\n");
                return 7;
            }
            for (const ocam::gui::Command& c : window.commands().commands()) {
                if (c.optionGroup == QStringLiteral("toolpaths") && c.action->isChecked()) {
                    std::printf("%s\n", c.id.toUtf8().constData());
                }
            }
        }
        return 0;
    }
    if (parser.isSet(screenshotPreferences)) {
        ocam::gui::PreferencesDialog dialog(window.commands());
        dialog.showPage(
            static_cast<ocam::gui::PreferencesDialog::Page>(parser.value(preferencesPage).toInt()));
        if (parser.isSet(preferencesType)) {
            dialog.showOperationType(parser.value(preferencesType).toStdString());
        }
        dialog.show();
        QTimer::singleShot(500, &app, [&] {
            QApplication::exit(dialog.grab().save(parser.value(screenshotPreferences)) ? 0 : 4);
        });
        return QApplication::exec();
    }
    keepAside(window); // with --quiet-windows: off the screen
    window.show();

    bool simulated = false;
    bool positioned = false;
    bool pathsSet = false;
    bool played = false;
    bool between = false;
    std::pair<int, std::size_t> playFrom;
    bool stopPlayed = false;
    std::vector<std::pair<int, std::size_t>> collisionStops;
    std::vector<std::size_t> collisionsAt; // the collisions at each stop
    std::size_t stopsSeen = 0;
    int opStartStage = 0; // --sim-play-op-start: 1 playing from the start, 2 playing into it
    if (parser.isSet(smokeTest)) {
        if (files.isEmpty()) {
            std::fprintf(stderr, "--smoke-test requires a file\n");
            return 2;
        }
        // Once, for the project opened: an import a test makes later finishes loading too.
        static bool smokeStarted = false;
        QObject::connect(&window, &ocam::gui::MainWindow::loadFinished, &app, [&](bool ok) {
            if (smokeStarted) {
                return;
            }
            smokeStarted = true;
            if (!ok) {
                QApplication::exit(3);
                return;
            }
            if (parser.isSet(screenshotOpenNotes)) {
                auto* notes = window.findChild<QMessageBox*>(QStringLiteral("openNotes"));
                if (!notes) {
                    std::fprintf(stderr, "no open notes box\n");
                    QApplication::exit(12);
                    return;
                }
                QApplication::processEvents();
                if (!notes->grab().save(parser.value(screenshotOpenNotes))) {
                    std::fprintf(stderr, "could not save the open notes box to %s\n",
                                 qPrintable(parser.value(screenshotOpenNotes)));
                    QApplication::exit(12);
                    return;
                }
            }
            // Wait for background toolpath generation, let the window paint, then capture.
            auto* poll = new QTimer(&app);
            QObject::connect(poll, &QTimer::timeout, &app, [&, poll] {
                if (MainWindowProbe(window).toolpathsBusy()) {
                    return;
                }
                if (parser.isSet(screenshotSim) && !simulated) {
                    // Simulate first, then capture once playback has drawn the final stock.
                    simulated = true;
                    if (parser.isSet(simLastSetup)) {
                        MainWindowProbe(window).selectLastSetup();
                    }
                    if (parser.isSet(simResolution)) {
                        SimulationPanelProbe(*MainWindowProbe(window).simulationPanel())
                            .setResolutionMm(parser.value(simResolution).toDouble());
                    }
                    window.simulateCurrentSetup();
                    return;
                }
                if (MainWindowProbe(window).simulationBusy()) {
                    return;
                }
                if (parser.isSet(simNewProjectTest)) {
                    poll->stop();
                    if (!MainWindowProbe(window).simulationMode()) {
                        std::fprintf(stderr, "not in simulation mode after simulating\n");
                        QApplication::exit(11);
                        return;
                    }
                    window.commands().find(QStringLiteral("file.new"))->action->trigger();
                    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("simulationDock"));
                    const bool left =
                        !MainWindowProbe(window).simulationMode() && dock && !dock->isVisible() &&
                        !OcctViewProbe(*MainWindowProbe(window).view()).simulationShown();
                    std::printf("new project: simulation mode %s\n", left ? "left" : "kept");
                    std::fflush(stdout);
                    QApplication::exit(left ? 0 : 11);
                    return;
                }
                if (parser.isSet(simPaths) && !pathsSet) {
                    pathsSet = true;
                    const QStringList parts = parser.value(simPaths).split(QLatin1Char(':'));
                    auto* combo = MainWindowProbe(window).simulationPanel()->findChild<QComboBox*>(
                        QStringLiteral("simulationPaths"));
                    const int index =
                        combo ? combo->findText(parts.value(0), Qt::MatchFixedString) : -1;
                    if (index < 0) {
                        std::fprintf(stderr, "unknown --sim-paths choice\n");
                        poll->stop();
                        QApplication::exit(2);
                        return;
                    }
                    combo->setCurrentIndex(index);
                    if (parts.size() > 1) {
                        SimulationPanelProbe(*MainWindowProbe(window).simulationPanel())
                            .setTrailLengthMm(parts.value(1).toDouble());
                    }
                    return; // The next poll waits for the frame this asked for.
                }
                if (parser.isSet(simPosition) && !positioned) {
                    positioned = true;
                    for (const QString& p : parser.values(machinePart)) {
                        const qsizetype eq = p.lastIndexOf(QLatin1Char('='));
                        SimulationPanelProbe(*MainWindowProbe(window).simulationPanel())
                            .setMachinePartShown(p.left(eq).toStdString(),
                                                 p.mid(eq + 1).toInt() != 0);
                    }
                    if (parser.isSet(simHideMachine)) {
                        SimulationPanelProbe(*MainWindowProbe(window).simulationPanel())
                            .setMachineShown(false);
                    }
                    const QStringList parts = parser.value(simPosition).split(QLatin1Char(':'));
                    MainWindowProbe(window).simulationPanel()->showPosition(
                        parts.value(0).toInt(), parts.value(1, QStringLiteral("0")).toULongLong());
                    return;
                }
                ocam::gui::SimulationPanel* panel = MainWindowProbe(window).simulationPanel();
                if (parser.isSet(simBetween) && !between) {
                    between = true;
                    const auto b = SimulationPanelProbe(*panel).showBetween(
                        parser.value(simBetween).toDouble());
                    std::printf("between: %.2f s of moves, tip %.2f %.2f %.2f, %s tool, axes %s\n",
                                b.duration, b.tip.x(), b.tip.y(), b.tip.z(),
                                b.oldTool ? "last" : "next", b.axes.c_str());
                    std::fflush(stdout);
                    return; // The next poll waits for the frame this asked for.
                }
                if (parser.isSet(simKeys)) {
                    // Each key in the 3D view moves playback; a key in a field does not.
                    SimulationPanelProbe probe(*panel);
                    QWidget* view = MainWindowProbe(window).view();
                    const auto press = [&](QWidget* to, int key) {
                        QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
                        QApplication::sendEvent(to, &down);
                        QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
                        QApplication::sendEvent(to, &up);
                        return probe.position();
                    };
                    const auto from = probe.position();
                    bool keysOk = true;
                    const auto expect = [&](const char* key, std::pair<int, std::size_t> at,
                                            std::pair<int, std::size_t> want) {
                        std::printf("%s: %d:%zu%s", key, at.first, at.second,
                                    at == want ? "" : " (wrong)");
                        keysOk = keysOk && at == want;
                    };
                    expect("key Right", press(view, Qt::Key_Right), {from.first, from.second + 1});
                    expect(", Left", press(view, Qt::Key_Left), from);
                    expect(", Down", press(view, Qt::Key_Down), {from.first + 1, 0});
                    expect(", Up", press(view, Qt::Key_Up), {from.first, 0});
                    auto* field = panel->findChild<QWidget*>(QStringLiteral("simResolution"));
                    expect(", Right in a field", press(field, Qt::Key_Right), {from.first, 0});
                    press(view, Qt::Key_Space);
                    const bool spacePlays = probe.playing();
                    press(view, Qt::Key_Space);
                    const bool paused = !probe.playing();
                    std::printf(", Space: %s, Space: %s\n", spacePlays ? "playing" : "not playing",
                                paused ? "paused" : "playing");
                    std::fflush(stdout);
                    if (!keysOk || !spacePlays || !paused) {
                        std::fprintf(stderr, "playback keys: a key went somewhere else\n");
                        poll->stop();
                        QApplication::exit(14);
                        return;
                    }
                }
                if (parser.isSet(simStopOnCollision)) {
                    // Each pause must be the next collision, named; then play on to the end.
                    const auto fail = [&](const char* why) {
                        std::fprintf(stderr, "stop on collision: %s\n", why);
                        poll->stop();
                        QApplication::exit(13);
                    };
                    if (!stopPlayed) {
                        stopPlayed = true;
                        // The collisions playback reaches from where it starts: after this
                        // position, or at it for a collision before an operation's first move (play
                        // from a colliding move goes on from it); from the end it starts over.
                        const auto from = SimulationPanelProbe(*panel).position();
                        const bool restart = SimulationPanelProbe(*panel).atEnd();
                        for (const auto& [p, n] :
                             SimulationPanelProbe(*panel).collisionPositions()) {
                            if (restart || p > from || (p == from && from.second == 0)) {
                                collisionStops.push_back(p);
                                collisionsAt.push_back(n);
                            }
                        }
                        if (collisionStops.empty()) {
                            fail("playback reaches no collisions from there");
                            return;
                        }
                        SimulationPanelProbe(*panel).setStopOnCollision(true);
                        SimulationPanelProbe(*panel).setFastestSpeed();
                        SimulationPanelProbe(*panel).play();
                        return;
                    }
                    if (SimulationPanelProbe(*panel).playing()) {
                        return;
                    }
                    const auto at = SimulationPanelProbe(*panel).position();
                    const std::string text = SimulationPanelProbe(*panel).stopText();
                    if (text.empty()) {
                        // Played to the end: every collision must have stopped it on the way.
                        std::printf("collision stops: %zu of %zu, ended at %d:%zu\n", stopsSeen,
                                    collisionStops.size(), at.first, at.second);
                        std::fflush(stdout);
                        if (stopsSeen != collisionStops.size()) {
                            fail("playback ended before stopping at every collision");
                            return;
                        }
                    } else {
                        const std::size_t selected =
                            SimulationPanelProbe(*panel).selectedCollisionRows().size();
                        std::printf("collision stop at %d:%zu (%zu selected): %s\n", at.first,
                                    at.second, selected, text.c_str());
                        std::fflush(stdout);
                        if (stopsSeen >= collisionStops.size() || at != collisionStops[stopsSeen]) {
                            fail("playback stopped where the next collision is not");
                            return;
                        }
                        if (selected != collisionsAt[stopsSeen]) {
                            fail("the list does not select every collision of the stop");
                            return;
                        }
                        ++stopsSeen;
                        SimulationPanelProbe(*panel).play();
                        return;
                    }
                }
                if (parser.isSet(simPlayOpStart) && opStartStage == 0) {
                    opStartStage = 1;
                    const auto fail = [&](const char* why) {
                        std::fprintf(stderr, "play from an operation's start: %s\n", why);
                        poll->stop();
                        QApplication::exit(15);
                    };
                    SimulationPanelProbe probe(*panel);
                    const auto paused = probe.shown();
                    if (paused.op < 1 || paused.move != 0) {
                        fail("give --sim-position <op>:0 with an operation before it");
                        return;
                    }
                    // Paused at the start and the first frame played: the same, the first move's.
                    probe.setSpeed(1.0);
                    probe.play();
                    const auto first = probe.shown();
                    std::printf("op start: paused %d:%zu %s tool %d \"%s\", played %d:%zu "
                                "%s tool %d \"%s\"\n",
                                paused.op, paused.move, paused.between >= 0.0 ? "between" : "at",
                                paused.toolOp, paused.label.c_str(), first.op, first.move,
                                first.between >= 0.0 ? "between" : "at", first.toolOp,
                                first.label.c_str());
                    std::fflush(stdout);
                    if (first.op != paused.op || first.move != 0 || first.fraction != 0.0 ||
                        first.between >= 0.0 || paused.between >= 0.0 ||
                        first.toolOp != paused.toolOp || first.label != paused.label ||
                        first.label.rfind("Move 0 of", 0) != 0) {
                        fail("playback does not start at the operation's first move as shown");
                        return;
                    }
                    // A mill's spindle tool (a lathe's tools are all on the turret).
                    const bool spindle = paused.toolOp >= 0;
                    if (spindle && paused.toolOp != paused.op) {
                        fail("the tool shown at the start is not the operation's");
                        return;
                    }
                    const int target = paused.op;
                    QTimer::singleShot(400, &app, [&, panel, target, spindle, fail] {
                        SimulationPanelProbe p(*panel);
                        const auto later = p.shown();
                        p.pause();
                        std::printf("op start: after 0.4 s at %d:%zu %s tool %d \"%s\"\n", later.op,
                                    later.move, later.between >= 0.0 ? "between" : "at",
                                    later.toolOp, later.label.c_str());
                        std::fflush(stdout);
                        if (later.op != target || later.between >= 0.0 ||
                            (spindle && later.toolOp != target)) {
                            fail("playback from the start went through the moves before it");
                            return;
                        }
                        // Into it from the last move of the operation before.
                        opStartStage = 2;
                        panel->showPosition(target - 1, p.moves(target - 1) - 1);
                        p.play();
                        auto* sample = new QTimer(&app);
                        auto labels = std::make_shared<std::vector<std::string>>();
                        auto lastTool = std::make_shared<bool>(false);
                        const auto started = std::chrono::steady_clock::now();
                        QObject::connect(sample, &QTimer::timeout, &app, [=, &opStartStage] {
                            SimulationPanelProbe s(*panel);
                            const auto at = s.shown();
                            if (at.op == target && at.between >= 0.0) {
                                const std::string text =
                                    at.label + (at.toolOp == target - 1 ? " (last tool)"
                                                : at.toolOp == target   ? " (next tool)"
                                                                        : " (no tool)");
                                if (labels->empty() || labels->back() != text) {
                                    labels->push_back(text);
                                }
                                *lastTool = *lastTool || at.toolOp == target - 1;
                                return;
                            }
                            const bool timedOut = std::chrono::steady_clock::now() - started >
                                                  std::chrono::seconds(60);
                            if (at.op < target && !timedOut && s.playing()) {
                                return;
                            }
                            sample->stop();
                            s.pause();
                            std::string seen;
                            for (const std::string& l : *labels) {
                                seen += (seen.empty() ? "" : ", ") + l;
                            }
                            std::printf("across: into %d:%zu, between: %s\n", at.op, at.move,
                                        seen.c_str());
                            std::fflush(stdout);
                            if (at.op != target || labels->empty() || (spindle && !*lastTool)) {
                                fail("playing into the operation did not show the moves before it");
                                return;
                            }
                            for (const std::string& l : *labels) {
                                if (l.find("first move") != std::string::npos ||
                                    l.rfind("Move ", 0) == 0) {
                                    fail("the moves between operations are not named");
                                    return;
                                }
                            }
                            opStartStage = 3;
                        });
                        sample->start(2);
                    });
                    return;
                }
                if (opStartStage == 1 || opStartStage == 2) {
                    return; // still playing
                }
                if (parser.isSet(simPlay) && !played) {
                    // Play from the position shown, then pause where playback got to.
                    played = true;
                    playFrom = SimulationPanelProbe(*panel).position();
                    SimulationPanelProbe(*panel).resetFrameCount();
                    SimulationPanelProbe(*panel).play();
                    QTimer::singleShot(static_cast<int>(parser.value(simPlay).toDouble() * 1000.0),
                                       &app, [panel] { SimulationPanelProbe(*panel).pause(); });
                    return;
                }
                if (SimulationPanelProbe(*panel).playing()) {
                    return;
                }
                if (parser.isSet(simPlay)) {
                    const auto at = SimulationPanelProbe(*panel).position();
                    std::printf("playback: from %d:%zu to %d:%zu, %d frames\n", playFrom.first,
                                playFrom.second, at.first, at.second,
                                SimulationPanelProbe(*panel).frameCount());
                    std::fflush(stdout);
                    if (at <= playFrom || SimulationPanelProbe(*panel).frameCount() < 2) {
                        std::fprintf(stderr, "playback did not advance\n");
                        poll->stop();
                        QApplication::exit(8);
                        return;
                    }
                }
                poll->stop();
                if (parser.isSet(reselectTest)) {
                    // A new resolution: nothing simulated (or being worked out) matches, so the
                    // stock is worked out afresh in the background (#240).
                    auto* resolution =
                        panel->findChild<QDoubleSpinBox*>(QStringLiteral("simResolution"));
                    const double fine = resolution->singleStep() * 2.0;
                    resolution->setValue(resolution->value() == fine ? fine * 1.5 : fine);
                    window.commands()
                        .find(QStringLiteral("view.inProcessStock"))
                        ->action->setChecked(true);
                    MainWindowProbe(window).selectOperation(0);
                    if (!SimulationPanelProbe(*panel).computingStock()) {
                        std::fprintf(stderr, "operation 0 is not being simulated\n");
                        QApplication::exit(10);
                        return;
                    }
                    auto* wait = new QTimer(&app);
                    QObject::connect(wait, &QTimer::timeout, &app, [&app, &window, panel, wait] {
                        const double reached = SimulationPanelProbe(*panel).simulationProgress();
                        if (!SimulationPanelProbe(*panel).computingStock()) {
                            wait->stop();
                            std::fprintf(stderr, "the simulation ended before it was checked\n");
                            QApplication::exit(10);
                            return;
                        }
                        if (reached < 0.05) {
                            return;
                        }
                        wait->stop();
                        MainWindowProbe(window).selectOperation(1);
                        MainWindowProbe(window).selectOperation(0);
                        const double after = SimulationPanelProbe(*panel).simulationProgress();
                        std::printf("progress: %.3f before picking, %.3f after\n", reached, after);
                        std::fflush(stdout);
                        if (after < reached) {
                            std::fprintf(stderr, "the simulation started over\n");
                            QApplication::exit(10);
                            return;
                        }
                        auto* done = new QTimer(&app);
                        QObject::connect(done, &QTimer::timeout, &app, [panel, done] {
                            if (!SimulationPanelProbe(*panel).computingStock() && !panel->busy()) {
                                done->stop();
                                QApplication::exit(
                                    SimulationPanelProbe(*panel).hasSimulation() ? 0 : 10);
                            }
                        });
                        done->start(50);
                    });
                    wait->start(10);
                    return;
                }
                if (parser.isSet(selectSetup)) {
                    MainWindowProbe(window).selectFirstSetup();
                }
                if (parser.isSet(selectOperation)) {
                    MainWindowProbe(window).selectOperation(parser.value(selectOperation).toInt());
                }
                if (parser.isSet(selectModel)) {
                    MainWindowProbe probe(window);
                    const QString which = parser.value(selectModel);
                    if (which == QStringLiteral("blank")) {
                        probe.selectFirstSetup();
                        QApplication::processEvents();
                        auto* add =
                            window.findChild<QPushButton*>(QStringLiteral("setupStockAsModel"));
                        if (!add) {
                            std::fprintf(stderr, "the setup's stock is not a prepared one\n");
                            QApplication::exit(2);
                            return;
                        }
                        add->click();
                        QApplication::processEvents();
                    }
                    const auto& models = probe.document()->project().models;
                    bool number = true;
                    const std::size_t n = which == QStringLiteral("blank")
                                              ? models.size() - 1
                                              : static_cast<std::size_t>(which.toUInt(&number));
                    if (!number || n >= models.size()) {
                        std::fprintf(stderr, "no model %s\n", qPrintable(which));
                        QApplication::exit(2);
                        return;
                    }
                    probe.selectModel(models[n].id);
                }
                if (parser.isSet(panelTab) && !showOperationTab(window, parser.value(panelTab))) {
                    std::fprintf(stderr, "no tab %s\n", qPrintable(parser.value(panelTab)));
                    QApplication::exit(2);
                    return;
                }
                // As clicking it: through the check box's own signals. A box that shows only
                // once the --set-choice is made (Use contact point under a boundary) is set
                // after it.
                bool flagLater = false;
                const auto setTheFlag = [&](bool last) {
                    const QStringList kv = parser.value(setFlag).split(QLatin1Char('='));
                    auto* check =
                        window.findChild<QCheckBox*>(QStringLiteral("param_") + kv.value(0));
                    if (!check) {
                        if (!last && parser.isSet(setChoice)) {
                            flagLater = true;
                            return true;
                        }
                        std::fprintf(stderr, "no box %s\n", qPrintable(parser.value(setFlag)));
                        QApplication::exit(2);
                        return false;
                    }
                    check->setChecked(kv.value(1) == QStringLiteral("on"));
                    QApplication::processEvents();
                    return true;
                };
                if (parser.isSet(setFlag) && !setTheFlag(false)) {
                    return;
                }
                if (parser.isSet(setChoice)) {
                    // As choosing it from the list: through the combo box's own signals.
                    const QStringList kv = parser.value(setChoice).split(QLatin1Char('='));
                    auto* combo =
                        window.findChild<QComboBox*>(QStringLiteral("param_") + kv.value(0));
                    if (!combo) {
                        combo = window.findChild<QComboBox*>(kv.value(0));
                    }
                    int at = combo ? combo->findData(kv.value(1)) : -1;
                    if (combo && at < 0) {
                        at = combo->findText(kv.value(1));
                    }
                    if (at < 0) {
                        std::fprintf(stderr, "no choice %s\n", qPrintable(parser.value(setChoice)));
                        QApplication::exit(2);
                        return;
                    }
                    combo->setCurrentIndex(at);
                    QApplication::processEvents();
                }
                if (flagLater && !setTheFlag(true)) {
                    return;
                }
                if (parser.isSet(screenshotTooltip)) {
                    // --run-command first, as for the other screenshots.
                    if (parser.isSet(runCommand)) {
                        const ocam::gui::Command* c =
                            window.commands().find(parser.value(runCommand));
                        if (!c) {
                            std::fprintf(stderr, "unknown command\n");
                            QApplication::exit(7);
                            return;
                        }
                        c->action->trigger();
                    }
                    // The tooltip a pause of the mouse on the field shows, once the page has
                    // redrawn for the choices above.
                    QTimer::singleShot(500, &app, [&] {
                        const QStringList fi = parser.value(tooltipOf).split(QLatin1Char('='));
                        QWidget* field = nullptr;
                        if (fi.value(0) == QStringLiteral("type")) {
                            // The operation's Type list: the field of the "Type" row.
                            for (QLabel* l : window.findChildren<QLabel*>()) {
                                if (l->text() == QStringLiteral("Type") && l->buddy()) {
                                    field = l->buddy();
                                }
                            }
                        } else {
                            field =
                                window.findChild<QWidget*>(QStringLiteral("param_") + fi.value(0));
                        }
                        // The page moves a field's tooltip to its row's label.
                        QWidget* at = field;
                        QString text = field ? field->toolTip() : QString();
                        for (QLabel* l : window.findChildren<QLabel*>()) {
                            if (field && l->buddy() &&
                                (l->buddy() == field || l->buddy()->isAncestorOf(field)) &&
                                !l->toolTip().isEmpty()) {
                                at = l;
                                text = l->toolTip();
                            }
                        }
                        if (field && fi.size() > 1) {
                            auto* combo = qobject_cast<QComboBox*>(field);
                            const int row = combo ? combo->findData(fi.value(1)) : -1;
                            text = row < 0 ? QString()
                                           : combo->itemData(row, Qt::ToolTipRole).toString();
                        }
                        if (text.isEmpty()) {
                            std::fprintf(stderr, "no tooltip of %s\n",
                                         qPrintable(parser.value(tooltipOf)));
                            QApplication::exit(2);
                            return;
                        }
                        if (fi.size() > 1) {
                            at = field;
                        }
                        QToolTip::showText(at->mapToGlobal(at->rect().center()), text, at);
                        QTimer::singleShot(500, &app, [&] {
                            QWidget* tip = nullptr;
                            for (QWidget* w : QApplication::topLevelWidgets()) {
                                if (w->inherits("QTipLabel") && w->isVisible()) {
                                    tip = w;
                                }
                            }
                            const bool saved =
                                tip && tip->grab().save(parser.value(screenshotTooltip));
                            if (!saved) {
                                std::fprintf(stderr, "failed to save the tooltip\n");
                            }
                            QApplication::exit(saved ? 0 : 4);
                        });
                    });
                    return;
                }
                if (parser.isSet(screenshotProperties)) {
                    // --run-command first, as for the other screenshots: the panel is saved
                    // with what the command left selected.
                    if (parser.isSet(runCommand)) {
                        const ocam::gui::Command* c =
                            window.commands().find(parser.value(runCommand));
                        if (!c) {
                            std::fprintf(stderr, "unknown command\n");
                            QApplication::exit(7);
                            return;
                        }
                        c->action->trigger();
                    }
                    // The panel with the room of a tall dock on its own, once it has redrawn for
                    // the choices above: in the small test window most of it is scrolled away.
                    QTimer::singleShot(500, &app, [&] {
                        auto* dock =
                            window.findChild<QDockWidget*>(QStringLiteral("propertiesDock"));
                        const QStringList wh = parser.value(propertiesSize).split(QLatin1Char('x'));
                        const QSize size(wh.value(0).toInt(), wh.value(1).toInt());
                        if (!dock || size.isEmpty()) {
                            std::fprintf(stderr, "no Properties dock, or a bad size\n");
                            QApplication::exit(2);
                            return;
                        }
                        // With --quiet-windows the floated dock, a window of its own, stays off
                        // the screen and out of the focus as the main window does.
                        const bool quiet = parser.isSet(quietWindows);
                        if (quiet) {
                            dock->setAttribute(Qt::WA_ShowWithoutActivating);
                        }
                        dock->setFloating(true);
                        if (quiet) {
                            dock->move(-20000, -20000);
                        }
                        dock->resize(size);
                        for (int i = 0; i < 5; ++i) {
                            QApplication::processEvents();
                            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                        }
                        const bool saved = MainWindowProbe(window).propertyPanel()->grab().save(
                            parser.value(screenshotProperties));
                        if (!saved) {
                            std::fprintf(stderr, "failed to save the Properties panel\n");
                        }
                        QApplication::exit(saved ? 0 : 4);
                    });
                    return;
                }
                if (parser.isSet(expectParams)) {
                    // What the operation's page shows once it has redrawn for the change.
                    QTimer::singleShot(500, &app, [&] {
                        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                        int failures = 0;
                        // A parameter's editor, else a widget by its object name.
                        auto find = [&](const QString& key) {
                            auto* w = window.findChild<QWidget*>(QStringLiteral("param_") + key);
                            return w ? w : window.findChild<QWidget*>(key);
                        };
                        auto shown = [&](const QString& key) {
                            const QWidget* w = find(key);
                            return w && !w->isHidden();
                        };
                        // The operation page's tab a widget is on.
                        auto tabOf = [](const QWidget* w) {
                            for (; w; w = w->parentWidget()) {
                                if (w->objectName().startsWith(QStringLiteral("tab_"))) {
                                    return w->objectName().mid(4);
                                }
                            }
                            return QString();
                        };
                        for (const QString& entry :
                             parser.value(expectParams)
                                 .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                            const QString key = entry.section(QLatin1Char('@'), 0, 0);
                            const QString tab = entry.section(QLatin1Char('@'), 1);
                            if (!shown(key)) {
                                std::fprintf(stderr, "%s is not shown\n", qPrintable(key));
                                ++failures;
                            } else if (!tab.isEmpty() && tabOf(find(key)) != tab) {
                                std::fprintf(stderr, "%s is on the %s tab, not %s\n",
                                             qPrintable(key), qPrintable(tabOf(find(key))),
                                             qPrintable(tab));
                                ++failures;
                            }
                        }
                        if (parser.isSet(expectTabs)) {
                            const auto* tabs =
                                window.findChild<QTabWidget*>(QStringLiteral("operationTabs"));
                            QStringList keys;
                            for (int i = 0; tabs && i < tabs->count(); ++i) {
                                keys << tabs->widget(i)->objectName().mid(4); // after "tab_"
                            }
                            if (keys.join(QLatin1Char(',')) != parser.value(expectTabs)) {
                                std::fprintf(stderr, "the page's tabs are %s\n",
                                             qPrintable(keys.join(QLatin1Char(','))));
                                ++failures;
                            }
                        }
                        for (const QString& key :
                             parser.value(expectNoParams)
                                 .split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                            if (shown(key)) {
                                std::fprintf(stderr, "%s is shown\n", qPrintable(key));
                                ++failures;
                            }
                        }
                        // Redrawn for the change, the page shows the tab it showed.
                        if (parser.isSet(panelTab)) {
                            const auto* tabs =
                                window.findChild<QTabWidget*>(QStringLiteral("operationTabs"));
                            const QWidget* tab = tabs ? tabs->currentWidget() : nullptr;
                            const QString want = QStringLiteral("tab_") + parser.value(panelTab);
                            if (!tab || tab->objectName() != want) {
                                std::fprintf(stderr, "the page shows %s, not %s\n",
                                             tab ? qPrintable(tab->objectName()) : "no tab",
                                             qPrintable(want));
                                ++failures;
                            }
                        }
                        QApplication::exit(failures == 0 ? 0 : 11);
                    });
                    return;
                }
                if (parser.isSet(toolpathData)) {
                    QApplication::exit(toolpathDataTest(window, parser.value(toolpathData),
                                                        parser.value(toolpathDataExpect)));
                    return;
                }
                if (parser.isSet(tappingFeed)) {
                    QApplication::exit(tappingFeedTest(window));
                    return;
                }
                if (parser.isSet(stockWait)) {
                    QApplication::exit(stockWaitTest(window));
                    return;
                }
                if (parser.isSet(coolantCheck)) {
                    QApplication::exit(coolantTest(window));
                    return;
                }
                if (parser.isSet(checkBoxText)) {
                    QApplication::exit(checkBoxTextTest(window));
                    return;
                }
                if (parser.isSet(toolpathIssues)) {
                    settleToolpaths(window);
                    QApplication::processEvents();
                    const auto* box = window.findChild<QLabel*>(QStringLiteral("toolpathIssues"));
                    const QString want = parser.value(toolpathIssues);
                    const QString shown = !box              ? QStringLiteral("no box")
                                          : box->isHidden() ? QStringLiteral("none")
                                                            : box->property("severity").toString();
                    std::printf("toolpath issues: %s%s%s\n", qPrintable(shown),
                                box && !box->isHidden() ? ": " : "",
                                box && !box->isHidden() ? qPrintable(box->text()) : "");
                    std::fflush(stdout);
                    QApplication::exit(shown == want ? 0 : 12);
                    return;
                }
                if (parser.isSet(projectView)) {
                    projectViewTest(window, parser.value(projectView));
                    return;
                }
                if (parser.isSet(toolPicksHoles)) {
                    QApplication::exit(toolPicksHolesTest(window, parser.value(toolPicksHoles),
                                                          parser.value(toolLibrary)));
                    return;
                }
                if (parser.isSet(chooseTool)) {
                    QApplication::exit(chooseToolTest(window, parser.value(chooseTool),
                                                      parser.value(toolLibrary)));
                    return;
                }
                if (parser.isSet(lockTestOption)) {
                    QApplication::exit(lockTest(window, parser.value(lockTestOption)));
                    return;
                }
                if (parser.isSet(agentAttach)) {
                    QApplication::exit(
                        ocam::gui::agentAttachTest(window, parser.value(agentAttach)));
                    return;
                }
                if (parser.isSet(dovetailBlank)) {
                    QApplication::exit(dovetailBlankTest(window, parser.value(dovetailBlank)));
                    return;
                }
                if (parser.isSet(modelStock)) {
                    const int code = modelStockTest(window, parser.value(modelStock));
                    if (parser.isSet(screenshotWindow)) {
                        window.grab().save(parser.value(screenshotWindow));
                    }
                    QApplication::exit(code);
                    return;
                }
                if (parser.isSet(heightPickTestOption)) {
                    QApplication::exit(heightPickTest(window));
                    return;
                }
                if (parser.isSet(heightHolesTestOption)) {
                    QApplication::exit(heightHolesTest(window));
                    return;
                }
                if (parser.isSet(heightSpindleTestOption)) {
                    QApplication::exit(heightSpindleTest(window));
                    return;
                }
                if (parser.isSet(heightChipTestOption)) {
                    QApplication::exit(heightChipTest(
                        window, parser.isSet(screenshot) ? parser.value(screenshot) : QString()));
                    return;
                }
                if (parser.isSet(pickHidesStockTestOption)) {
                    QApplication::exit(pickHidesStockTest(window));
                    return;
                }
                if (parser.isSet(pickHidesToolpathsTestOption)) {
                    QApplication::exit(pickHidesToolpathsTest(window));
                    return;
                }
                if (parser.isSet(pickHidesAllStockTestOption)) {
                    QApplication::exit(
                        pickHidesAllStockTest(window, parser.value(pickHidesAllStockTestOption)));
                    return;
                }
                if (parser.isSet(loadLimitTestOption)) {
                    QApplication::exit(ocam::gui::checkLoadLimit(window));
                    return;
                }
                if (parser.isSet(turningSpindleTestOption)) {
                    QApplication::exit(ocam::gui::checkTurningSpindle(window));
                    return;
                }
                if (parser.isSet(formulaPlacesTestOption)) {
                    QApplication::exit(ocam::gui::checkFormulaPlaces(
                        window, parser.value(formulaPlacesTestOption)));
                    return;
                }
                if (parser.isSet(projectVariablesTestOption)) {
                    QApplication::exit(ocam::gui::checkProjectVariables(
                        window, parser.value(projectVariablesTestOption)));
                    return;
                }
                if (parser.isSet(setupSheetTestOption)) {
                    QApplication::exit(
                        ocam::gui::checkSetupSheet(window, parser.value(setupSheetTestOption)));
                    return;
                }
                if (parser.isSet(insertTestOption)) {
                    QApplication::exit(ocam::gui::checkInserts(window));
                    return;
                }
                if (parser.isSet(screenshotSnippetsOption)) {
                    QApplication::exit(ocam::gui::screenshotSnippets(
                        window, parser.value(screenshotSnippetsOption)));
                    return;
                }
                if (parser.isSet(inspectionTestOption)) {
                    QApplication::exit(ocam::gui::checkInspections(
                        window, parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                               : QString()));
                    return;
                }
                if (parser.isSet(inspectionDefaultsTestOption)) {
                    QApplication::exit(ocam::gui::checkInspectionDefaults(
                        window, parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                               : QString()));
                    return;
                }
                if (parser.isSet(inspectionPickTestOption)) {
                    QApplication::exit(ocam::gui::checkInspectionPicks(window));
                    return;
                }
                if (parser.isSet(inspectionDimensionScreenshotsOption)) {
                    QApplication::exit(ocam::gui::screenshotInspectionDimensions(
                        window, parser.value(inspectionDimensionScreenshotsOption)));
                    return;
                }
                if (parser.isSet(inProcessNoBoxTestOption)) {
                    QApplication::exit(ocam::gui::checkInProcessNoBox(window));
                    return;
                }
                if (parser.isSet(inProcessBackgroundTestOption)) {
                    QApplication::exit(ocam::gui::checkInProcessBackground(window));
                    return;
                }
                if (parser.isSet(geometryRowsTestOption)) {
                    QApplication::exit(ocam::gui::checkGeometryRows(
                        window, parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                               : QString()));
                    return;
                }
                if (parser.isSet(pickExitTestOption)) {
                    QApplication::exit(ocam::gui::checkPickExit(
                        window, parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                               : QString()));
                    return;
                }
                if (parser.isSet(pickWaitsTestOption)) {
                    QApplication::exit(ocam::gui::checkPickWaits(
                        window, parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                               : QString()));
                    return;
                }
                if (parser.isSet(treeStockTestOption)) {
                    QApplication::exit(ocam::gui::checkTreeStock(
                        window, parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                               : QString()));
                    return;
                }
                if (parser.isSet(modelEyeTestOption)) {
                    QApplication::exit(ocam::gui::checkModelEye(
                        window, parser.value(modelEyeTestOption),
                        parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                       : QString()));
                    return;
                }
                if (parser.isSet(treeRenameTestOption)) {
                    QApplication::exit(ocam::gui::checkTreeRename(
                        window, parser.isSet(screenshotWindow) ? parser.value(screenshotWindow)
                                                               : QString()));
                    return;
                }
                if (parser.isSet(libraryHolderTestOption)) {
                    QApplication::exit(ocam::gui::checkLibraryHolder(
                        window, parser.value(libraryHolderTestOption)));
                    return;
                }
                if (parser.isSet(editToolTestOption)) {
                    QApplication::exit(
                        ocam::gui::checkEditTool(window, parser.value(editToolTestOption)));
                    return;
                }
                if (parser.isSet(appUpdateTestOption)) {
                    QApplication::exit(
                        ocam::gui::checkAppUpdate(window, parser.value(appUpdateTestOption)));
                    return;
                }
                if (parser.isSet(appUpdateRealOption)) {
                    ocam::gui::runRealUpdate(window, parser.value(appUpdateRealOption));
                    return;
                }
                if (parser.isSet(copyHoldersTestOption)) {
                    QApplication::exit(
                        ocam::gui::checkCopyHolders(window, parser.value(copyHoldersTestOption)));
                    return;
                }
                if (parser.isSet(librariesMenuTestOption)) {
                    QApplication::exit(ocam::gui::checkLibrariesMenu(
                        window, parser.value(librariesMenuTestOption)));
                    return;
                }
                if (parser.isSet(fileOpenTestOption)) {
                    QApplication::exit(
                        ocam::gui::checkFileOpen(window, parser.value(fileOpenTestOption)));
                    return;
                }
                if (parser.isSet(unfinishedEditsTestOption)) {
                    QApplication::exit(ocam::gui::checkUnfinishedEdits(
                        window, parser.value(unfinishedEditsTestOption)));
                    return;
                }
                if (parser.isSet(helpMenuTestOption)) {
                    QApplication::exit(
                        ocam::gui::checkHelpMenu(window, parser.value(helpMenuTestOption),
                                                 parser.value(helpMenuScreenshotOption)));
                    return;
                }
                for (std::size_t i = 0; i < postsCheckOptions.size(); ++i) {
                    if (parser.isSet(postsCheckOptions[i])) {
                        QApplication::exit(
                            postsChecks[i].run(window, parser.value(postsCheckOptions[i])));
                        return;
                    }
                }
                if (parser.isSet(wrappedPickTestOption)) {
                    QApplication::exit(ocam::gui::checkWrappedPick(window));
                    return;
                }
                if (parser.isSet(postsScreenshotsOption)) {
                    QApplication::exit(ocam::gui::savePostsScreenshots(
                        window, parser.value(postsScreenshotsOption)));
                    return;
                }
                if (parser.isSet(menuScreenshotOption)) {
                    QApplication::exit(ocam::gui::saveMenuScreenshot(
                        window, parser.value(menuTitleOption), parser.value(menuScreenshotOption)));
                    return;
                }
                if (parser.isSet(showStockTestOption)) {
                    QApplication::exit(showStockTest(window, parser.value(showStockTestOption)));
                    return;
                }
                if (parser.isSet(stockTogglesTestOption)) {
                    QApplication::exit(
                        stockTogglesTest(window, parser.value(stockTogglesTestOption)));
                    return;
                }
                if (parser.isSet(toolpathDataLong)) {
                    QApplication::exit(
                        toolpathDataLongTest(window, parser.value(toolpathDataLong)));
                    return;
                }
                if (parser.isSet(runCommand)) {
                    const ocam::gui::Command* c = window.commands().find(parser.value(runCommand));
                    if (!c) {
                        std::fprintf(stderr, "unknown command\n");
                        QApplication::exit(7);
                        return;
                    }
                    c->action->trigger();
                }
                if (parser.isSet(screenshotPlacement)) {
                    auto* placing = MainWindowProbe(window).placeOnMachine();
                    if (!placing) {
                        std::fprintf(stderr, "no setup to place\n");
                        QApplication::exit(7);
                        return;
                    }
                    QTimer::singleShot(500, &app, [&, placing] {
                        auto point = [](const QString& text) {
                            const QStringList xyz = text.split(QLatin1Char(','));
                            return ocam::Vec3(xyz.value(0).toDouble(), xyz.value(1).toDouble(),
                                              xyz.value(2).toDouble());
                        };
                        if (parser.isSet(placeWork)) {
                            std::printf("work pick: %s\n",
                                        SetupPlacementPanelProbe(*placing)
                                            .clickWork(point(parser.value(placeWork)))
                                            .c_str());
                        }
                        if (parser.isSet(placeBox)) {
                            std::printf("box pick: %s\n",
                                        SetupPlacementPanelProbe(*placing)
                                            .pickStockBoxPoint(parser.value(placeBox).toInt())
                                            .c_str());
                        }
                        if (parser.isSet(placeOn)) {
                            std::printf("machine pick: %s\n",
                                        SetupPlacementPanelProbe(*placing)
                                            .clickMachine(point(parser.value(placeOn)))
                                            .c_str());
                        }
                        if (parser.isSet(placeMouseDrag)) {
                            std::printf("mouse drag: %s\n",
                                        SetupPlacementPanelProbe(*placing)
                                            .dragHandleWithMouse(parser.value(placeMouseDrag) ==
                                                                 QStringLiteral("ring"))
                                            .c_str());
                            std::fflush(stdout);
                        }
                        if (parser.isSet(placeDrag)) {
                            std::printf("drag: %s\n",
                                        SetupPlacementPanelProbe(*placing).dragHandle().c_str());
                        }
                        if (parser.isSet(placeUndo)) {
                            const auto* undo = window.commands().find(QStringLiteral("edit.undo"));
                            const auto* redo = window.commands().find(QStringLiteral("edit.redo"));
                            SetupPlacementPanelProbe probe(*placing);
                            const std::string dragged = probe.turnAndShift();
                            const bool canUndo = undo && undo->action->isEnabled();
                            if (canUndo) {
                                undo->action->trigger();
                            }
                            const std::string undone = probe.turnAndShift();
                            const bool canRedo = redo && redo->action->isEnabled();
                            if (canRedo) {
                                redo->action->trigger();
                            }
                            std::printf("undo: dragged %s; undone (%s) %s; redone (%s) %s\n",
                                        dragged.c_str(), canUndo ? "enabled" : "disabled",
                                        undone.c_str(), canRedo ? "enabled" : "disabled",
                                        probe.turnAndShift().c_str());
                            std::fflush(stdout);
                        }
                        std::printf("placement: %s\n",
                                    SetupPlacementPanelProbe(*placing).statusText().c_str());
                        std::fflush(stdout);
                        const bool saved = SetupPlacementPanelProbe(*placing).snapshot().save(
                            parser.value(screenshotPlacement));
                        // In the properties' place until Done, which commits the placement and
                        // brings the properties back.
                        auto* dock =
                            window.findChild<QDockWidget*>(QStringLiteral("propertiesDock"));
                        const bool inDock = dock && dock->widget() == placing;
                        auto* done =
                            placing->findChild<QPushButton*>(QStringLiteral("placementDone"));
                        if (done) {
                            done->click();
                        }
                        for (int i = 0; i < 20; ++i) {
                            QApplication::processEvents();
                        }
                        const auto* first =
                            MainWindowProbe(window).document()
                                ? &MainWindowProbe(window).document()->project().setups.front()
                                : nullptr;
                        std::printf("in the properties' place: %s, done: %s\n",
                                    inDock ? "yes" : "no",
                                    dock && dock->widget() != placing && first && first->placement
                                        ? "placed"
                                        : "not placed");
                        std::fflush(stdout);
                        QApplication::exit(saved ? 0 : 4);
                    });
                    return;
                }
                if (parser.isSet(selectAddsTest)) {
                    const QStringList points = parser.value(selectAddsTest).split(QLatin1Char('/'));
                    const auto point = [points](int k) {
                        const QStringList c = points.value(k).split(QLatin1Char(','));
                        return ocam::Vec3(c.value(0).toDouble(), c.value(1).toDouble(),
                                          c.value(2).toDouble());
                    };
                    const auto* add = window.commands().find(QStringLiteral("operation.trace2d"));
                    if (points.size() != 2 || !add) {
                        QApplication::exit(2);
                        return;
                    }
                    add->action->trigger();
                    QTimer::singleShot(1000, &app, [&, point] {
                        showOperationTab(window, QStringLiteral("geometry"));
                        const QStringList problems = selectAddsCheck(window, point(0), point(1));
                        for (const QString& p : problems) {
                            std::printf("FAIL: %s\n", p.toUtf8().constData());
                        }
                        if (problems.isEmpty()) {
                            std::printf("select adds then deselects: ok\n");
                        }
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            window.grab().save(parser.value(screenshotWindow));
                        }
                        QApplication::exit(problems.isEmpty() ? 0 : 8);
                    });
                    return;
                }
                if (parser.isSet(geometryTabTest)) {
                    const QString value = parser.value(geometryTabTest);
                    const qsizetype colon = value.indexOf(QLatin1Char(':'));
                    const QStringList c = value.left(colon).split(QLatin1Char(','));
                    const auto* add = window.commands().find(QStringLiteral("operation.contour2d"));
                    if (colon < 0 || c.size() != 3 || !add) {
                        QApplication::exit(2);
                        return;
                    }
                    const ocam::Vec3 first(c.value(0).toDouble(), c.value(1).toDouble(),
                                           c.value(2).toDouble());
                    const QString png = value.mid(colon + 1);
                    add->action->trigger();
                    QTimer::singleShot(1000, &app, [&, first, png] {
                        const QStringList problems =
                            geometryTabCheck(window, first, png, parser.isSet(quietWindows));
                        for (const QString& p : problems) {
                            std::printf("FAIL: %s\n", p.toUtf8().constData());
                        }
                        if (problems.isEmpty()) {
                            std::printf("geometry tab: ok\n");
                        }
                        std::fflush(stdout);
                        QApplication::exit(problems.isEmpty() ? 0 : 8);
                    });
                    return;
                }
                if (parser.isSet(contourSettingsPlaceTest)) {
                    const QStringList c =
                        parser.value(contourSettingsPlaceTest).split(QLatin1Char(','));
                    const ocam::Vec3 edge(c.value(0).toDouble(), c.value(1).toDouble(),
                                          c.value(2).toDouble());
                    const auto* add = window.commands().find(QStringLiteral("operation.contour2d"));
                    if (c.size() != 3 || !add) {
                        QApplication::exit(2);
                        return;
                    }
                    add->action->trigger();
                    QTimer::singleShot(1000, &app, [&, edge] {
                        showOperationTab(window, QStringLiteral("geometry"));
                        const QStringList problems = contourSettingsPlaceCheck(window, edge);
                        for (const QString& p : problems) {
                            std::printf("FAIL: %s\n", p.toUtf8().constData());
                        }
                        if (problems.isEmpty()) {
                            std::printf("contour settings place: ok\n");
                        }
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            window.grab().save(parser.value(screenshotWindow));
                        }
                        QApplication::exit(problems.isEmpty() ? 0 : 8);
                    });
                    return;
                }
                if (parser.isSet(openContourTest)) {
                    const QStringList points =
                        parser.value(openContourTest).split(QLatin1Char('/'));
                    const auto point = [points](int k) {
                        const QStringList c = points.value(k).split(QLatin1Char(','));
                        return ocam::Vec3(c.value(0).toDouble(), c.value(1).toDouble(),
                                          c.value(2).toDouble());
                    };
                    const auto* add = window.commands().find(QStringLiteral("operation.contour2d"));
                    if (points.size() != 3 || !add) {
                        QApplication::exit(2);
                        return;
                    }
                    add->action->trigger();
                    QTimer::singleShot(1000, &app, [&, point] {
                        showOperationTab(window, QStringLiteral("geometry"));
                        const QStringList problems =
                            openContourCheck(window, point(0), point(1), point(2),
                                             parser.isSet(screenshotWindow)
                                                 ? QString(parser.value(screenshotWindow))
                                                       .replace(QStringLiteral(".png"),
                                                                QStringLiteral("_settings.png"))
                                                 : QString());
                        for (const QString& p : problems) {
                            std::printf("FAIL: %s\n", p.toUtf8().constData());
                        }
                        if (problems.isEmpty()) {
                            std::printf("open contour pick: ok\n");
                        }
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            window.grab().save(parser.value(screenshotWindow));
                        }
                        QApplication::exit(problems.isEmpty() ? 0 : 8);
                    });
                    return;
                }
                if (parser.isSet(openContourPathTest)) {
                    const QStringList points =
                        parser.value(openContourPathTest).split(QLatin1Char('/'));
                    const auto point = [points](int k) {
                        const QStringList c = points.value(k).split(QLatin1Char(','));
                        return ocam::Vec3(c.value(0).toDouble(), c.value(1).toDouble(),
                                          c.value(2).toDouble());
                    };
                    const auto* add = window.commands().find(QStringLiteral("operation.contour2d"));
                    if (points.size() != 4 || !add) {
                        QApplication::exit(2);
                        return;
                    }
                    add->action->trigger();
                    QTimer::singleShot(1000, &app, [&, point] {
                        showOperationTab(window, QStringLiteral("geometry"));
                        const QStringList problems =
                            openContourPathCheck(window, point(0), point(1), point(2), point(3));
                        for (const QString& p : problems) {
                            std::printf("FAIL: %s\n", p.toUtf8().constData());
                        }
                        if (problems.isEmpty()) {
                            std::printf("open contour path: ok\n");
                        }
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            window.grab().save(parser.value(screenshotWindow));
                        }
                        QApplication::exit(problems.isEmpty() ? 0 : 8);
                    });
                    return;
                }
                if (parser.isSet(tracePickTest)) {
                    const auto* add = window.commands().find(QStringLiteral("operation.trace2d"));
                    if (!add) {
                        std::fprintf(stderr, "no command to add a trace\n");
                        QApplication::exit(7);
                        return;
                    }
                    add->action->trigger();
                    QTimer::singleShot(1000, &app, [&] {
                        showOperationTab(window, QStringLiteral("geometry"));
                        const QString selectText =
                            QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
                        for (QPushButton* b : window.findChildren<QPushButton*>()) {
                            if (b->text() == selectText && b->isVisible()) {
                                b->click();
                                break;
                            }
                        }
                        ocam::gui::OcctView* view = MainWindowProbe(window).view();
                        view->snapView(V3d_Zpos, false);
                        for (const QString& text :
                             parser.value(tracePickTest).split(QLatin1Char('/'))) {
                            const QStringList c = text.split(QLatin1Char(','));
                            const ocam::Vec3 at(c.value(0).toDouble(), c.value(1).toDouble(),
                                                c.value(2).toDouble());
                            const QString picked = OcctViewProbe(*view).pickAt(
                                OcctViewProbe(*view).widgetPoint(at), true);
                            std::printf("picked: %s\n", picked.toUtf8().constData());
                            emit view->selectionChanged(picked);
                            QCoreApplication::processEvents();
                        }
                        QTimer::singleShot(1000, &app, [&] {
                            const auto& setup =
                                MainWindowProbe(window).document()->project().setups.front();
                            if (setup.operations.empty() ||
                                setup.operations.back().type != "trace2d") {
                                std::fprintf(stderr, "no trace was added\n");
                                QApplication::exit(7);
                                return;
                            }
                            const auto& op = setup.operations.back();
                            std::map<ocam::Uuid, std::vector<int>> edges;
                            for (const auto& ref : op.geometry) {
                                if (ref.type == ocam::cad::SubShapeType::Edge) {
                                    edges[ref.modelId].push_back(ref.index);
                                }
                            }
                            int chains = 0;
                            int open = 0;
                            for (const auto& [model, indices] : edges) {
                                if (const auto* m =
                                        MainWindowProbe(window).document()->model(model)) {
                                    for (const auto& chain : ocam::cad::edgeChains(
                                             *m, indices, ocam::Transform3::Identity())) {
                                        ++chains;
                                        open += chain.path.isClosed() ? 0 : 1;
                                    }
                                }
                            }
                            std::printf("trace edges: %zu, chains: %d, open: %d\n",
                                        op.geometry.size(), chains, open);
                            std::fflush(stdout);
                            if (parser.isSet(screenshotWindow)) {
                                window.grab().save(parser.value(screenshotWindow));
                            }
                            QApplication::exit(
                                op.geometry.size() >= 2 && chains == 1 && open == 1 ? 0 : 8);
                        });
                    });
                    return;
                }
                if (parser.isSet(holePickTest)) {
                    const QStringList args = parser.value(holePickTest).split(QLatin1Char('/'));
                    const QStringList c = args.value(0).split(QLatin1Char(','));
                    if (args.size() != 3 || c.size() != 3) {
                        QApplication::exit(2);
                        return;
                    }
                    const ocam::Vec3 at(c[0].toDouble(), c[1].toDouble(), c[2].toDouble());
                    const bool sameZ = args[1] == QStringLiteral("1");
                    const std::size_t expected = args[2].toULongLong();
                    const auto* add = window.commands().find(QStringLiteral("operation.drill"));
                    if (!add) {
                        std::fprintf(stderr, "no command to add a drilling operation\n");
                        QApplication::exit(7);
                        return;
                    }
                    std::vector<ocam::Uuid> before;
                    for (const auto& s : MainWindowProbe(window).document()->project().setups) {
                        for (const auto& op : s.operations) {
                            before.push_back(op.id);
                        }
                    }
                    add->action->trigger();
                    QTimer::singleShot(1000, &app, [&, at, sameZ, expected, before] {
                        showOperationTab(window, QStringLiteral("geometry"));
                        auto* sameSize =
                            window.findChild<QCheckBox*>(QStringLiteral("geometrySameSizeHoles"));
                        auto* level =
                            window.findChild<QCheckBox*>(QStringLiteral("geometrySameZHoles"));
                        if (!sameSize || !level) {
                            std::fprintf(stderr, "no hole picking options\n");
                            QApplication::exit(7);
                            return;
                        }
                        sameSize->setChecked(true);
                        level->setChecked(sameZ);
                        const QString selectText =
                            QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
                        for (QPushButton* b : window.findChildren<QPushButton*>()) {
                            if (b->text() == selectText && b->isVisible()) {
                                b->click();
                                break;
                            }
                        }
                        ocam::gui::OcctView* view = MainWindowProbe(window).view();
                        view->snapView(V3d_XposYnegZpos, false);
                        const QString picked =
                            OcctViewProbe(*view).pickAt(OcctViewProbe(*view).widgetPoint(at), true);
                        std::printf("picked: %s\n", picked.toUtf8().constData());
                        emit view->selectionChanged(picked);
                        QCoreApplication::processEvents();
                        // The holes of the drilling operation this check added (not of one the
                        // file already had).
                        const auto drilled = [&window, before]() -> std::optional<std::size_t> {
                            for (const auto& s :
                                 MainWindowProbe(window).document()->project().setups) {
                                for (const auto& op : s.operations) {
                                    if (op.type == "drill" &&
                                        std::find(before.begin(), before.end(), op.id) ==
                                            before.end()) {
                                        return op.geometry.size();
                                    }
                                }
                            }
                            return std::nullopt;
                        };
                        QTimer::singleShot(1000, &app, [&, drilled, expected] {
                            if (!drilled()) {
                                std::fprintf(stderr, "no drilling operation was added\n");
                                QApplication::exit(7);
                                return;
                            }
                            const std::size_t holes = *drilled();
                            auto* list = window.findChild<QListWidget*>(
                                QStringLiteral("operationGeometryList"));
                            const int rows = list ? list->count() : -1;
                            std::printf("holes selected: %zu, rows: %d\n", holes, rows);
                            std::fflush(stdout);
                            if (parser.isSet(screenshotWindow) &&
                                !window.grab().save(parser.value(screenshotWindow))) {
                                QApplication::exit(4);
                                return;
                            }
                            if (holes != expected || rows != static_cast<int>(holes)) {
                                QApplication::exit(8);
                                return;
                            }
                            // Each hole is a row of its own, removed on its own.
                            list->setCurrentRow(0);
                            const QString removeText =
                                QCoreApplication::translate("ocam::gui::PropertyPanel", "Remove");
                            for (QPushButton* b : window.findChildren<QPushButton*>()) {
                                if (b->text() == removeText && b->isVisible()) {
                                    b->click();
                                    break;
                                }
                            }
                            QTimer::singleShot(500, &app, [drilled, expected] {
                                const std::size_t left = drilled().value_or(0);
                                std::printf("holes after Remove: %zu\n", left);
                                std::fflush(stdout);
                                QApplication::exit(left + 1 == expected ? 0 : 8);
                            });
                        });
                    });
                    return;
                }
                QTimer::singleShot(500, &app, [&] {
                    if (parser.isSet(hoverTest)) {
                        for (QPushButton* b : window.findChildren<QPushButton*>()) {
                            if (b->text() ==
                                QCoreApplication::translate("ocam::gui::PropertyPanel", "Select")) {
                                b->click();
                                break;
                            }
                        }
                        ocam::gui::OcctView* view = MainWindowProbe(window).view();
                        view->snapView(V3d_Zpos, false);
                        // Sweep along the middle row until an edge's outline lights up.
                        int lit = 0;
                        const int y = view->height() / 2;
                        for (int x = 0; x < view->width() && lit == 0; x += 2) {
                            lit = OcctViewProbe(*view).hoverAt(QPoint(x, y));
                        }
                        std::printf("outline edges lit: %d\n", lit);
                        OcctViewProbe(*view).dumpImage(parser.value(hoverTest));
                        if (lit == 0) {
                            QApplication::exit(6);
                            return;
                        }
                    }
                    if (parser.isSet(wcsAxisTest)) {
                        const QStringList c = parser.value(wcsAxisTest).split(QLatin1Char(','));
                        if (c.size() != 3) {
                            QApplication::exit(2);
                            return;
                        }
                        const ocam::Vec3 at(c[0].toDouble(), c[1].toDouble(), c[2].toDouble());
                        const QString xz = QCoreApplication::translate("ocam::gui::PropertyPanel",
                                                                       "X and Z from picks");
                        // The WCS axes (the stock has axes of its own, DL-0103).
                        if (auto* combo =
                                window.findChild<QComboBox*>(QStringLiteral("setupWcsAxes"))) {
                            combo->setCurrentIndex(combo->findText(xz));
                        }
                        QTimer::singleShot(1000, &app, [&, at] {
                            if (auto* b = window.findChild<QPushButton*>(
                                    QStringLiteral("setupWcsPickFirst"))) {
                                b->click(); // X from
                            }
                            ocam::gui::OcctView* view = MainWindowProbe(window).view();
                            view->snapView(V3d_Zpos, false);
                            const QString picked =
                                OcctViewProbe(*view).pickAt(OcctViewProbe(*view).widgetPoint(at));
                            emit view->selectionChanged(picked);
                            std::printf("picked: %s\n", picked.toUtf8().constData());
                            QTimer::singleShot(1000, &app, [&] {
                                const auto& setup =
                                    MainWindowProbe(window).document()->project().setups.front();
                                const ocam::Vec3 x = setup.wcs.xAxis.normalized();
                                std::printf("WCS X: %.6f %.6f %.6f\n", x.x(), x.y(), x.z());
                                // Flip: the WCS X runs the other way, and the stock stays on the
                                // part as it was (DL-0103).
                                const ocam::Uuid id = setup.id;
                                const auto stock =
                                    MainWindowProbe(window).document()->stockShape(id);
                                auto* flip = window.findChild<QCheckBox*>(
                                    QStringLiteral("setupWcsFlipFirst"));
                                if (!flip || !flip->isEnabled()) {
                                    std::printf("FLIP MOVED THE STOCK: no Flip to click\n");
                                    QApplication::exit(9);
                                    return;
                                }
                                flip->click();
                                QTimer::singleShot(1000, &app, [&, id, x, stock] {
                                    const auto* doc = MainWindowProbe(window).document();
                                    const auto* now = doc->project().findSetup(id);
                                    const bool reversed =
                                        now && (now->wcs.xAxis.normalized() + x).norm() < 1e-9;
                                    const bool stays = stock && doc->stockShape(id) == stock;
                                    std::printf(reversed && stays
                                                    ? "flipped: WCS X reversed, the stock stays\n"
                                                    : "FLIP MOVED THE STOCK\n");
                                    std::fflush(stdout);
                                    QApplication::exit(reversed && stays ? 0 : 9);
                                });
                            });
                        });
                        return;
                    }
                    if (parser.isSet(wcsFlipUnpickedTest)) {
                        const QStringList problems = wcsFlipUnpickedCheck(window);
                        for (const QString& problem : problems) {
                            std::printf("FLIP WITHOUT A PICK FAILED: %s\n", qPrintable(problem));
                        }
                        if (problems.isEmpty()) {
                            std::printf("flip without a pick: ok\n");
                        }
                        std::fflush(stdout);
                        QApplication::exit(problems.isEmpty() ? 0 : 9);
                        return;
                    }
                    if (parser.isSet(wcsPickTest)) {
                        // Origin from: Picked point (the page is rebuilt after each edit).
                        const QString point =
                            QCoreApplication::translate("ocam::gui::PropertyPanel", "Picked point");
                        bool chosen = false;
                        for (QComboBox* c : window.findChildren<QComboBox*>()) {
                            if (const int i = c->findText(point); i >= 0) {
                                c->setCurrentIndex(i);
                                chosen = true;
                                break;
                            }
                        }
                        if (!chosen) {
                            std::fprintf(stderr, "no Origin from choice\n");
                            QApplication::exit(7);
                            return;
                        }
                        QTimer::singleShot(1000, &app, [&] {
                            const QString pickText =
                                QCoreApplication::translate("ocam::gui::PropertyPanel", "Pick");
                            for (QPushButton* b : window.findChildren<QPushButton*>()) {
                                if (b->text() == pickText && b->isVisible()) {
                                    b->click();
                                    break;
                                }
                            }
                            ocam::gui::OcctView* view = MainWindowProbe(window).view();
                            view->snapView(V3d_Zpos, false);
                            const QString picked =
                                OcctViewProbe(*view).pickAt(view->rect().center());
                            emit view->selectionChanged(picked); // as a click in the view does
                            std::printf("picked: %s\n", picked.toUtf8().constData());
                            QTimer::singleShot(1500, &app, [&] {
                                const auto& o = MainWindowProbe(window)
                                                    .document()
                                                    ->project()
                                                    .setups.front()
                                                    .originFrom;
                                const bool shown =
                                    o && o->from == ocam::document::OriginFrom::Point && o->point &&
                                    o->point->type == ocam::cad::SubShapeType::Face;
                                if (parser.isSet(screenshotWindow)) {
                                    window.grab().save(parser.value(screenshotWindow));
                                }
                                QApplication::exit(shown ? 0 : 8);
                            });
                        });
                        return;
                    }
                    if (parser.isSet(operationOrientationTestOption)) {
                        QApplication::exit(operationOrientationTest(window));
                        return;
                    }
                    if (parser.isSet(orientationTestOption)) {
                        QApplication::exit(orientationTest(window, parser.value(screenshotWindow)));
                        return;
                    }
                    if (parser.isSet(limitsTestOption)) {
                        QApplication::exit(limitsTest(window));
                        return;
                    }
                    if (parser.isSet(orbitTestOption)) {
                        QApplication::exit(
                            ocam::gui::checkOrbit(window, parser.value(screenshotWindow)));
                        return;
                    }
                    if (parser.isSet(viewResizeTestOption)) {
                        QApplication::exit(ocam::gui::checkViewResize(window));
                        return;
                    }
                    if (parser.isSet(treeOrganizeTestOption)) {
                        QApplication::exit(treeOrganizeTest(window));
                        return;
                    }
                    if (parser.isSet(patternFolderTestOption)) {
                        QApplication::exit(
                            patternFolderTest(window, parser.value(patternFolderTestOption)));
                        return;
                    }
                    if (parser.isSet(setupDoubleClickTestOption)) {
                        QApplication::exit(setupDoubleClickTest(window));
                        return;
                    }
                    if (parser.isSet(isometricSideTestOption)) {
                        QApplication::exit(isometricSideTest(window));
                        return;
                    }
                    if (parser.isSet(toolpathOrientTestOption)) {
                        QApplication::exit(
                            toolpathOrientTest(window, parser.value(toolpathOrientTestOption)));
                        return;
                    }
                    if (parser.isSet(turnedOverSimTestOption)) {
                        QApplication::exit(
                            turnedOverSimTest(window, parser.value(turnedOverSimTestOption)));
                        return;
                    }
                    if (parser.isSet(flippedWcsSimTestOption)) {
                        QApplication::exit(
                            flippedWcsSimTest(window, parser.value(flippedWcsSimTestOption)));
                        return;
                    }
                    if (parser.isSet(toolOrderTestOption)) {
                        QApplication::exit(toolOrderTest(window));
                        return;
                    }
                    if (parser.isSet(wcsTurnTest)) {
                        QApplication::exit(wcsTurnTestRun(window, parser.value(wcsTurnTest)));
                        return;
                    }
                    if (parser.isSet(keepWorkholdingTest)) {
                        QApplication::exit(
                            keepWorkholdingTestRun(window, parser.value(keepWorkholdingTest)));
                        return;
                    }
                    if (parser.isSet(fixtureHitsTest)) {
                        QApplication::exit(
                            fixtureHitsTestRun(window, parser.value(screenshotWindow)));
                        return;
                    }
                    if (parser.isSet(pageWidthTest)) {
                        QApplication::exit(pageWidthTestRun(window, parser.value(pageWidthTest)));
                        return;
                    }
                    if (parser.isSet(workholdingAxisTest)) {
                        QApplication::exit(
                            workholdingAxisTestRun(window, parser.value(screenshotWindow)));
                        return;
                    }
                    if (parser.isSet(workholdingSetupTest)) {
                        if (!parser.isSet(workholdingFolder)) {
                            // It empties the library folder: never the user's.
                            std::fprintf(stderr, "--workholding-setup-test needs "
                                                 "--workholding-folder\n");
                            QApplication::exit(2);
                            return;
                        }
                        QApplication::exit(
                            workholdingSetupTestRun(window, parser.value(screenshotWindow)));
                        return;
                    }
                    if (parser.isSet(parallelsTestOption)) {
                        QApplication::exit(ocam::gui::checkParallels(
                            window, parser.value(workholdingFileOption).toStdU16String(),
                            parser.value(parallelsTestOption).toStdU16String()));
                        return;
                    }
                    if (parser.isSet(softJawsTestOption)) {
                        QApplication::exit(ocam::gui::checkSoftJaws(
                            window, parser.value(softJawsTestOption).toStdU16String()));
                        return;
                    }
                    if (parser.isSet(jawOffsetTestOption)) {
                        QApplication::exit(
                            ocam::gui::checkJawOffset(window, parser.value(jawOffsetTestOption)));
                        return;
                    }
                    if (parser.isSet(jawsTest)) {
                        namespace doc = ocam::document;
                        auto* changing =
                            const_cast<doc::Document*>(MainWindowProbe(window).document());
                        ocam::Uuid hardId;
                        ocam::Uuid softId;
                        doc::WorkholdingTemplate soft;
                        ::ocam::test::edit(*changing).modify("Jaws", [&](doc::Project& p) {
                            const auto sets = testJawSets(p.workholdings.front());
                            hardId = sets.first.id;
                            softId = sets.second.id;
                            soft = sets.second;
                            p.workholdings.push_back(sets.first);
                            p.workholdings.push_back(sets.second);
                        });
                        QApplication::processEvents();
                        const auto& setup = [&]() -> const doc::Setup& {
                            return MainWindowProbe(window).document()->project().setups.front();
                        };
                        // The jaws are chosen and set in the workholding dialog (DL-0078), which
                        // edits a snapshot: OK takes it.
                        ocam::gui::WorkholdingSetupDialog* dialog = nullptr;
                        const auto settle = [] {
                            for (int i = 0; i < 3; ++i) {
                                QApplication::processEvents();
                            }
                        };
                        const auto edited = [&]() -> const doc::Setup& {
                            return dialog->edited().project().setups.front();
                        };
                        const auto close = [&] {
                            dialog->accept();
                            dialog = nullptr;
                            settle();
                            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                            settle();
                        };
                        const auto combo = [&](const char* name) {
                            return dialog->findChild<QComboBox*>(QString::fromLatin1(name));
                        };
                        const auto length = [&](const char* name) {
                            return dialog->findChild<ocam::gui::LengthSpinBox*>(
                                QString::fromLatin1(name));
                        };
                        const auto note = [&] {
                            auto* label = dialog ? dialog->findChild<QLabel*>(
                                                       QStringLiteral("setupJawPlacement"))
                                                 : nullptr;
                            return label ? label->text().toStdString() : std::string("(none)");
                        };
                        int failed = 0;
                        const auto check = [&](const char* what, bool passed) {
                            std::printf("%s: %s | %s\n", what, passed ? "ok" : "WRONG",
                                        note().c_str());
                            failed += passed ? 0 : 1;
                        };
                        const auto entry = [&](const QString& text) {
                            const bool found =
                                WorkholdingSetupDialogProbe(*dialog).chooseJaws(text);
                            settle();
                            return found;
                        };
                        // Every label in the dialog saying a problem: one, under the view.
                        const auto problems = [&] {
                            QStringList all;
                            for (QLabel* l : dialog->findChildren<QLabel*>()) {
                                if ((l->objectName() == QStringLiteral("workholdingSetupProblem") &&
                                     !l->text().isEmpty()) ||
                                    l->text().contains(QStringLiteral("can't reach")) ||
                                    l->text().contains(QStringLiteral("grips an outside"))) {
                                    all << l->text();
                                }
                            }
                            return all;
                        };
                        const auto labelled = [&](const QString& text) {
                            const auto labels = dialog->findChildren<QLabel*>();
                            return std::any_of(labels.begin(), labels.end(),
                                               [&](QLabel* l) { return l->text() == text; });
                        };
                        const auto section = [&](const char* key) {
                            return window.findChild<QToolButton*>(QStringLiteral("sectionHead_") +
                                                                  QString::fromLatin1(key));
                        };
                        const auto open = [&](const char* key) {
                            auto* head = section(key);
                            return head && head->isChecked();
                        };
                        check("usual sections open, no jaws section",
                              open("wcs") && open("stock") && open("workholding") &&
                                  !section("jaws") && !open("fixtures"));

                        dialog = MainWindowProbe(window).setUpWorkholding(setup().id);
                        settle();
                        check("hard jaws chosen",
                              dialog && entry(QStringLiteral("Step jaws (test) (OD)")) &&
                                  edited().workholding->jawSet == hardId);
                        check(
                            "no option field, no serration, no reverse box",
                            !combo("setupJawOption") &&
                                !dialog->findChild<QSpinBox*>(
                                    QStringLiteral("setupJawSerration")) &&
                                !dialog->findChild<QCheckBox*>(QStringLiteral("setupJawReversed")));
                        auto* grip = combo("setupJawGrip");
                        check("Part gripping: OD / ID",
                              grip && grip->itemText(0) == QStringLiteral("OD") &&
                                  grip->itemText(1) == QStringLiteral("ID"));
                        check("jaw position and first jaw along in the dialog",
                              combo("setupJawPosition") && combo("setupJawAlong") &&
                                  labelled(QStringLiteral("First jaw along")));
                        // A set's ways on are entries of the one list: reversed, its step grips
                        // an inside diameter, so an outside grip is refused, said once.
                        check("reversed entry, said once why not",
                              entry(QStringLiteral("Step jaws (test) (Reversed (ID))")) &&
                                  edited().workholding->jawOption == "Reversed (ID)" &&
                                  problems().size() == 1 &&
                                  problems().front().contains(QStringLiteral("outside diameter")));
                        check("OD entry holds the stock",
                              entry(QStringLiteral("Step jaws (test) (OD)")) &&
                                  edited().workholding->jawOption == "OD" && problems().isEmpty() &&
                                  note().find("holds") != std::string::npos);
                        auto* offset = length("setupJawStopOffset");
                        if (offset) {
                            offset->setMm(5.0);
                            settle();
                        }
                        check("stock 5 off the stop face",
                              edited().workholding->stopOffset == 5.0 && problems().isEmpty() &&
                                  note().find("holds") != std::string::npos);
                        // Jaw position Manual, opened beyond the jaws' reach: drawn as far as they
                        // go, said once and briefly.
                        if (auto* position = combo("setupJawPosition")) {
                            position->setCurrentIndex(1); // Manual
                            settle();
                        }
                        if (auto* opening = length("setupJawOpening")) {
                            opening->setMm(200.0);
                            settle();
                        }
                        std::printf("out of reach: %s\n",
                                    problems().join(QStringLiteral(" | ")).toUtf8().constData());
                        check("out of reach: said once, briefly",
                              problems().size() == 1 &&
                                  problems().front().startsWith(
                                      QStringLiteral("The jaws can't reach Ø200.000 mm: on "
                                                     "step 'Inner' they grip Ø")) &&
                                  !problems().front().contains(QStringLiteral("travel")));
                        if (parser.isSet(screenshotWindow)) {
                            QString reach = parser.value(screenshotWindow);
                            reach.insert(reach.lastIndexOf(QLatin1Char('.')),
                                         QStringLiteral("_out_of_reach"));
                            for (int i = 0; i < 50; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(10);
                            }
                            WorkholdingSetupDialogProbe(*dialog).snapshot().save(reach);
                        }
                        if (auto* position = combo("setupJawPosition")) {
                            position->setCurrentIndex(0); // Auto
                            settle();
                        }
                        check("the project unchanged until OK", !setup().workholding->jawSet);
                        close();
                        check("OK takes the set and its offset",
                              setup().workholding->jawSet == hardId &&
                                  setup().workholding->jawOption == "OD" &&
                                  setup().workholding->stopOffset == 5.0 &&
                                  setup().workholding->jaws == doc::JawSetting::OnStock);
                        const auto* named =
                            window.findChild<QLabel*>(QStringLiteral("setupJawSetName"));
                        check(
                            "the page names the set, and no jaw fields",
                            named && named->text() == QStringLiteral("Step jaws (test) (OD)") &&
                                !section("jaws") &&
                                !window.findChild<QComboBox*>(QStringLiteral("setupJawSet")) &&
                                !window.findChild<QComboBox*>(QStringLiteral("setupJawPosition")) &&
                                !window.findChild<QComboBox*>(QStringLiteral("setupJawAlong")) &&
                                !window.findChild<QComboBox*>(QStringLiteral("setupJawGrip")) &&
                                !window.findChild<ocam::gui::LengthSpinBox*>(
                                    QStringLiteral("setupJawStopOffset")));
                        if (parser.isSet(screenshotWindow)) {
                            QString panelPath = parser.value(screenshotWindow);
                            panelPath.insert(panelPath.lastIndexOf(QLatin1Char('.')),
                                             QStringLiteral("_panel"));
                            for (int i = 0; i < 50; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(10);
                            }
                            if (auto* label =
                                    window.findChild<QWidget*>(QStringLiteral("setupJawSetName"))) {
                                for (QWidget* w = label->parentWidget(); w; w = w->parentWidget()) {
                                    if (auto* area = qobject_cast<QScrollArea*>(w)) {
                                        area->ensureWidgetVisible(label, 0, 250);
                                        break;
                                    }
                                }
                                QApplication::processEvents();
                            }
                            window.grab().save(panelPath);
                        }

                        // A set no setup uses leaves the project: the soft one is put back.
                        if (!MainWindowProbe(window).document()->project().findWorkholding(
                                softId)) {
                            ::ocam::test::edit(*changing).modify("Soft jaws", [&](doc::Project& p) {
                                p.workholdings.push_back(soft);
                            });
                            settle();
                        }
                        dialog = MainWindowProbe(window).setUpWorkholding(setup().id);
                        settle();
                        entry(QStringLiteral("Soft jaws (test)"));
                        for (const char* name : {"setupSoftBoreDepth", "setupSoftBoreClamp"}) {
                            if (auto* box = length(name)) {
                                box->setMm(std::string_view(name) == "setupSoftBoreDepth" ? 12.0
                                                                                          : 30.0);
                                settle();
                            }
                        }
                        check("soft jaws bored", edited().workholding->jawSet == softId &&
                                                     edited().workholding->softBore &&
                                                     note().find("Bored to") != std::string::npos);
                        close();
                        if (auto* add = window.findChild<QPushButton*>(
                                QStringLiteral("setupAddSoftJawOp"))) {
                            add->click();
                            settle();
                        }
                        check("boring operation added from the page",
                              setup().workholding->jawSet == softId &&
                                  !setup().operations.empty() &&
                                  setup().operations.front().type == "turn_soft_jaws");
                        std::printf("jaws test: %s\n", failed == 0 ? "all ok" : "WRONG");
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            for (int i = 0; i < 50; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(10);
                            }
                            window.grab().save(parser.value(screenshotWindow));
                            // The 3D view (a grab of the window leaves it black): the soft set on
                            // each master jaw.
                            QString view = parser.value(screenshotWindow);
                            view.insert(view.lastIndexOf(QLatin1Char('.')),
                                        QStringLiteral("_view"));
                            MainWindowProbe(window).view()->snapView(V3d_XposYnegZpos, false);
                            OcctViewProbe(*MainWindowProbe(window).view()).dumpImage(view);
                        }
                        QApplication::exit(failed == 0 ? 0 : 6);
                        return;
                    }
                    if (parser.isSet(setupMachineListTest)) {
                        // The libraries opened from the setup page's lists, as a user does: the
                        // list's own "Manage..." entry, clicked in its pop-up. Using a machine
                        // there, or closing, rebuilds the page and the list with it.
                        namespace doc = ocam::document;
                        if (!parser.isSet(settingsDir) || !parser.isSet(fittingsFolder)) {
                            // It points the machine library at a folder of its own.
                            std::fprintf(stderr, "--setup-machine-list-test needs --settings-dir "
                                                 "and --fittings-folder\n");
                            QApplication::exit(2);
                            return;
                        }
                        std::filesystem::create_directories(
                            std::filesystem::path(parser.value(fittingsFolder).toStdU16String()));
                        const QTemporaryDir machines;
                        QSettings().setValue(QStringLiteral("machineLibraryFolder"),
                                             machines.path());
                        const auto& project = [&]() -> const doc::Project& {
                            return MainWindowProbe(window).document()->project();
                        };
                        const auto setup = [&]() -> const doc::Setup& {
                            return project().setups.front();
                        };
                        ocam::machine::Machine mine = doc::machineFor(project(), setup());
                        mine.id = "my-test-lathe";
                        mine.name = "My lathe (test)";
                        ocam::gui::MachineLibrary::save(mine);
                        const auto settle = [] {
                            for (int i = 0; i < 10; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(10);
                            }
                        };
                        int failed = 0;
                        const auto check = [&](const char* what, bool passed) {
                            std::printf("%s: %s\n", what, passed ? "ok" : "WRONG");
                            std::fflush(stdout);
                            failed += passed ? 0 : 1;
                        };
                        // Does `act` to the dialog of that class once the list has opened it
                        // (modal: it opens in an event loop of its own).
                        const auto onOpen = [&app](const char* className,
                                                   std::function<void(QDialog*)> act) {
                            auto* watch = new QTimer(&app);
                            auto tries = std::make_shared<int>(0);
                            QObject::connect(
                                watch, &QTimer::timeout, &app, [watch, tries, className, act] {
                                    auto* d =
                                        qobject_cast<QDialog*>(QApplication::activeModalWidget());
                                    if (d && d->inherits(className)) {
                                        watch->stop();
                                        watch->deleteLater();
                                        act(d);
                                    } else if (++*tries > 500) {
                                        watch->stop();
                                        watch->deleteLater();
                                    }
                                });
                            watch->start(20);
                        };
                        const auto machineList = [&] {
                            return window.findChild<QComboBox*>(QStringLiteral("setupMachine"));
                        };
                        const std::string before = setup().machine;
                        const QString setupName = QString::fromStdString(setup().name);
                        // The machine list as shown: its headings and entries in order (the
                        // separators left out), the current entry marked with a *.
                        const auto machineListShown = [&] {
                            QStringList shown;
                            QComboBox* box = machineList();
                            for (int i = 0; box && i < box->count(); ++i) {
                                if (ocam::gui::isListHeading(box, i)) {
                                    shown << QStringLiteral("[%1]").arg(box->itemText(i));
                                } else if (!box->itemText(i).isEmpty()) {
                                    shown << (i == box->currentIndex() ? QStringLiteral("*")
                                                                       : QString()) +
                                                 box->itemText(i);
                                }
                            }
                            std::printf("machine list: %s\n",
                                        qPrintable(shown.join(QStringLiteral(" | "))));
                            return shown;
                        };
                        // No built-in is listed but the one the setup is on.
                        const auto builtinsListed = [&] {
                            int n = 0;
                            QComboBox* box = machineList();
                            for (const ocam::machine::Machine* m :
                                 ocam::machine::builtinMachines()) {
                                for (int i = 0; box && i < box->count(); ++i) {
                                    n +=
                                        box->itemData(i).toString() == QString::fromStdString(m->id)
                                            ? 1
                                            : 0;
                                }
                            }
                            return n;
                        };
                        // The page built again from the project (the library was set after it
                        // was first built).
                        if (auto* props = window.findChild<ocam::gui::PropertyPanel*>()) {
                            props->showSelection({ocam::gui::Selection::Kind::Setup, setup().id});
                        }
                        settle();
                        const ocam::machine::Machine* onBuiltin =
                            ocam::machine::builtinMachine(before);
                        const QString builtinName =
                            onBuiltin ? QString::fromStdString(onBuiltin->name) : QString();
                        check("the setup is on a built-in, no copy in the project",
                              onBuiltin && !project().findMachine(before));
                        check("the list: the built-in the setup is on (current), the library, "
                              "Manage; no other built-in",
                              machineListShown() ==
                                      QStringList{QStringLiteral("*") + builtinName +
                                                      QStringLiteral(" (built-in)"),
                                                  QStringLiteral("[In your library]"),
                                                  QStringLiteral("My lathe (test)"),
                                                  QStringLiteral("Manage machine library...")} &&
                                  builtinsListed() == 1);

                        bool opened = false;
                        if (parser.isSet(setupMachineListClose)) {
                            // Manage machine library..., then Close: nothing changes.
                            const std::string undoBefore =
                                MainWindowProbe(window).document()->undoLabel();
                            onOpen("ocam::gui::MachineLibraryDialog", [&](QDialog* d) {
                                opened = true;
                                d->reject();
                            });
                            check("the machine list has Manage machine library...",
                                  chooseInPopup(machineList(),
                                                QStringLiteral("Manage machine library...")));
                            settle();
                            check("the library opened from the list and closed, nothing changed",
                                  opened && setup().machine == before && machineList() &&
                                      MainWindowProbe(window).document()->undoLabel() ==
                                          undoBefore);
                        } else if (parser.isSet(setupMachineListBuiltin)) {
                            // Manage machine library..., the built-ins shown (it opens on the
                            // built-in the setup is on), another built-in lathe Used for the
                            // setup: the setup names it, the project takes no copy.
                            const ocam::machine::Machine* other = nullptr;
                            for (const ocam::machine::Machine* m :
                                 ocam::machine::builtinMachines()) {
                                if (!other && m->lathe && m->id != before) {
                                    other = m;
                                }
                            }
                            check("another built-in lathe", other != nullptr);
                            const QString otherName =
                                other ? QString::fromStdString(other->name) : QString();
                            bool builtinsShown = false;
                            onOpen("ocam::gui::MachineLibraryDialog", [&](QDialog* d) {
                                opened = true;
                                auto* shownBox =
                                    d->findChild<QCheckBox*>(QStringLiteral("showBuiltins"));
                                builtinsShown = shownBox && shownBox->isChecked();
                                auto* list =
                                    d->findChild<QListWidget*>(QStringLiteral("machineList"));
                                QListWidgetItem* row = nullptr;
                                for (int i = 0; list && i < list->count(); ++i) {
                                    if (!list->item(i)->isHidden() &&
                                        list->item(i)->text().startsWith(otherName +
                                                                         QStringLiteral("  "))) {
                                        row = list->item(i);
                                    }
                                }
                                QPushButton* use = nullptr;
                                for (QPushButton* b : d->findChildren<QPushButton*>()) {
                                    if (b->text().startsWith(QStringLiteral("Use for"))) {
                                        use = b;
                                    }
                                }
                                if (otherName.isEmpty() || !row || !use || !use->isVisible()) {
                                    d->reject();
                                    return;
                                }
                                list->setCurrentItem(row);
                                QApplication::processEvents();
                                use->click();
                            });
                            check("the machine list has Manage machine library...",
                                  chooseInPopup(machineList(),
                                                QStringLiteral("Manage machine library...")));
                            settle();
                            check("the library opened on the setup's built-in, built-ins shown",
                                  opened && builtinsShown);
                            check("the setup uses the built-in chosen, no copy in the project",
                                  other && setup().machine == other->id &&
                                      project().findMachine(other->id) == nullptr);
                            check("one undo step",
                                  other && MainWindowProbe(window).document()->undoLabel() ==
                                               "Use machine " + other->name);
                            check(
                                "the list: the built-in chosen (current), the library, Manage",
                                machineListShown() ==
                                        QStringList{QStringLiteral("*") + otherName +
                                                        QStringLiteral(" (built-in)"),
                                                    QStringLiteral("[In your library]"),
                                                    QStringLiteral("My lathe (test)"),
                                                    QStringLiteral("Manage machine library...")} &&
                                    builtinsListed() == 1);
                        } else {
                            // Manage machine library..., then Use for the setup.
                            const ocam::document::Project beforeUse = project();
                            QString useText;
                            onOpen("ocam::gui::MachineLibraryDialog", [&](QDialog* d) {
                                opened = true;
                                auto* list =
                                    d->findChild<QListWidget*>(QStringLiteral("machineList"));
                                const auto rows =
                                    list ? list->findItems(QStringLiteral("My lathe (test)"),
                                                           Qt::MatchStartsWith)
                                         : QList<QListWidgetItem*>();
                                QPushButton* use = nullptr;
                                for (QPushButton* b : d->findChildren<QPushButton*>()) {
                                    if (b->text().startsWith(QStringLiteral("Use for"))) {
                                        use = b;
                                    }
                                }
                                if (rows.isEmpty() || !use || !use->isVisible()) {
                                    d->reject();
                                    return;
                                }
                                list->setCurrentItem(rows.front());
                                QApplication::processEvents();
                                useText = use->text();
                                use->click();
                            });
                            check("the machine list has Manage machine library...",
                                  chooseInPopup(machineList(),
                                                QStringLiteral("Manage machine library...")));
                            settle();
                            std::printf("use button: %s\n", qPrintable(useText));
                            check("the library opened from the list, its Use for the setup",
                                  opened && useText == QStringLiteral("Use for ") + setupName);
                            check("the setup uses the machine chosen",
                                  setup().machine == "my-test-lathe" &&
                                      project().findMachine("my-test-lathe") != nullptr);
                            check("one undo step",
                                  MainWindowProbe(window).document()->undoLabel() ==
                                      "Use machine My lathe (test)");
                            check("Undo and Redo of taking the machine are exact",
                                  undoesExactly(window, beforeUse));
                            std::printf("machine list shows: %s\n",
                                        machineList() ? qPrintable(machineList()->currentText())
                                                      : "(no list)");
                            check("the page shows it",
                                  machineList() && machineList()->currentText() ==
                                                       QStringLiteral("My lathe (test)"));
                            check(
                                "the list: the project's (current), Manage; no built-in",
                                machineListShown() ==
                                        QStringList{QStringLiteral("[In this project]"),
                                                    QStringLiteral("*My lathe (test)"),
                                                    QStringLiteral("Manage machine library...")} &&
                                    builtinsListed() == 0);

                            // The library's copy changed after the project took it (the user
                            // gave odd stations another kind of block): the page says so beside
                            // the machine list, and Update gives the project the library's.
                            const auto newerHint = [&] {
                                return window.findChild<QLabel*>(
                                    QStringLiteral("setupMachineNewer"));
                            };
                            const auto updateButton = [&] {
                                return window.findChild<QPushButton*>(
                                    QStringLiteral("setupMachineUpdate"));
                            };
                            // The page built again from the project, as after any change.
                            const auto rebuild = [&] {
                                if (auto* props = window.findChild<ocam::gui::PropertyPanel*>()) {
                                    props->showSelection(
                                        {ocam::gui::Selection::Kind::Setup, setup().id});
                                }
                                settle();
                            };
                            const ocam::machine::Machine* own =
                                project().findMachine("my-test-lathe");
                            std::printf("revision: the project's copy %d\n",
                                        own ? own->revision : -1);
                            check("the library counted its first save, the project took it",
                                  own && own->revision == 1);
                            check("no Update while the copies are the same",
                                  newerHint() == nullptr && updateButton() == nullptr);
                            // Saved again unchanged: the same revision.
                            ocam::gui::MachineLibrary::save(*own);
                            rebuild();
                            check("saved unchanged, still no Update",
                                  newerHint() == nullptr && updateButton() == nullptr &&
                                      ocam::gui::MachineLibrary::load().front().machine.revision ==
                                          1);
                            ocam::machine::Machine changed = *own;
                            check("the machine is a lathe", changed.lathe.has_value());
                            if (changed.lathe) {
                                changed.lathe->turret.stationMounts = {
                                    {{1, 3}, {"Milling unit (test)", "Bolt-on (test)"}}};
                            }
                            ocam::gui::MachineLibrary::save(changed);
                            rebuild();
                            std::printf("note: %s\n",
                                        newerHint() ? qPrintable(newerHint()->text()) : "(none)");
                            QPushButton* update = updateButton();
                            check("Update beside the machine list, with a note",
                                  newerHint() && update && machineList() &&
                                      update->parentWidget() == machineList()->parentWidget());
                            const ocam::document::Project beforeUpdate = project();
                            if (update) {
                                update->click();
                                settle();
                            }
                            own = project().findMachine("my-test-lathe");
                            check("the project's copy is the library's",
                                  own && own->lathe && changed.lathe && own->revision == 2 &&
                                      own->lathe->turret.stationMounts ==
                                          changed.lathe->turret.stationMounts &&
                                      std::count_if(project().machines.begin(),
                                                    project().machines.end(),
                                                    [](const ocam::machine::Machine& m) {
                                                        return m.id == "my-test-lathe";
                                                    }) == 1);
                            check("its own undo step",
                                  MainWindowProbe(window).document()->undoLabel() ==
                                      "Update machine My lathe (test) from the library");
                            check("Undo and Redo of the update are exact",
                                  undoesExactly(window, beforeUpdate));
                            own = project().findMachine("my-test-lathe");
                            check("the note is gone", newerHint() == nullptr &&
                                                          updateButton() == nullptr &&
                                                          setup().machine == "my-test-lathe");

                            // The library's file changed outside the library (the revision not
                            // counted): it differs at the same revision, and Update is offered.
                            ocam::machine::Machine edited = *own;
                            if (edited.lathe) {
                                edited.lathe->turret.stationMounts.front().stations = {1, 3, 5};
                            }
                            ocam::machine::saveMachine(edited, ocam::gui::MachineLibrary::folder() /
                                                                   "my-test-lathe.json");
                            rebuild();
                            check("a file changed outside the library: Update and a note",
                                  updateButton() && newerHint());
                            // A project copy newer than the library's is left as it is.
                            ocam::machine::Machine older = edited;
                            older.revision = 1;
                            ocam::machine::saveMachine(older, ocam::gui::MachineLibrary::folder() /
                                                                  "my-test-lathe.json");
                            rebuild();
                            check("a library copy of a lower revision: no Update",
                                  updateButton() == nullptr && newerHint() == nullptr);
                        }

                        // The turret's Manage blocks... and the tailstock's Manage centres..., then
                        // Close: in the run that closes the machine library (one opening of it a
                        // run).
                        if (parser.isSet(setupMachineListClose)) {
                            // The turret's Manage blocks..., then Close: in the turret window.
                            check("the turret window opens from the setup page",
                                  openTurretWindow(window) != nullptr);
                            settle();
                            opened = false;
                            onOpen("ocam::gui::LatheFittingsDialog", [&](QDialog* d) {
                                opened = true;
                                d->reject();
                            });
                            const bool blocks = chooseInPopup(
                                window.findChild<QComboBox*>(QStringLiteral("setupStationBlock1")),
                                QStringLiteral("Manage blocks..."));
                            settle();
                            check("the blocks library opened from a station's list and closed",
                                  blocks && opened &&
                                      window.findChild<QComboBox*>(
                                          QStringLiteral("setupStationBlock1")) != nullptr);

                            // The tailstock's Manage centres...: the setup given a tailstock first.
                            for (QCheckBox* box : window.findChildren<QCheckBox*>()) {
                                if (box->text() == QStringLiteral("Tailstock") &&
                                    !box->isChecked()) {
                                    box->click();
                                    settle();
                                    break;
                                }
                            }
                            opened = false;
                            onOpen("ocam::gui::LatheFittingsDialog", [&](QDialog* d) {
                                opened = true;
                                d->reject();
                            });
                            const bool centres =
                                chooseInPopup(window.findChild<QComboBox*>(
                                                  QStringLiteral("setupTailstockCentre")),
                                              QStringLiteral("Manage centres..."));
                            settle();
                            check("the centres library opened from the centre list and closed",
                                  centres && opened && setup().tailstock.has_value() &&
                                      window.findChild<QComboBox*>(
                                          QStringLiteral("setupTailstockCentre")) != nullptr);
                        }
                        std::printf("before: %s\n", before.c_str());
                        std::printf("setup machine list test: %s\n",
                                    failed == 0 ? "all ok" : "WRONG");
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            window.grab().save(parser.value(screenshotWindow));
                        }
                        QApplication::exit(failed == 0 ? 0 : 6);
                        return;
                    }
                    if (parser.isSet(turretWindowShot)) {
                        // A look at a project's turret: its window, on a station.
                        ocam::gui::TurretWindow* turret = openTurretWindow(window);
                        if (!turret) {
                            std::fprintf(stderr, "the turret window did not open\n");
                            QApplication::exit(1);
                            return;
                        }
                        turret->preview()->setStation(parser.value(turretWindowShot).toInt());
                        // Large, for close looks cut from it (off the screen, any size goes).
                        turret->resize(2560, 1600);
                        for (int i = 0; i < 60; ++i) {
                            QApplication::processEvents();
                            QThread::msleep(10);
                        }
                        std::printf("turret window: %s\n",
                                    qPrintable(TurretPreviewProbe(*turret->preview()).note()));
                        for (const auto& [name, colour] :
                             TurretPreviewProbe(*turret->preview()).partColours()) {
                            if (name.rfind("T0", 0) == 0 || name.rfind("T1", 0) == 0) {
                                std::printf("  %s %06X\n", name.c_str(), colour);
                            }
                        }
                        if (parser.isSet(screenshotWindow)) {
                            const QString file = parser.value(screenshotWindow);
                            QString view = file;
                            view.insert(view.lastIndexOf(QLatin1Char('.')),
                                        QStringLiteral("_preview"));
                            OcctViewProbe(*TurretPreviewProbe(*turret->preview()).view())
                                .dumpImage(view);
                            turret->grab().save(file);
                        }
                        QApplication::exit(0);
                        return;
                    }
                    if (parser.isSet(sketchTest)) {
                        // The sketch mode (DL-0105), driven as the mouse and the tool bar do.
                        using K = ocam::sketch::ConstraintKind;
                        int failed = 0;
                        const auto check = [&](const char* what, bool passed) {
                            std::printf("%s: %s\n", what, passed ? "ok" : "WRONG");
                            std::fflush(stdout);
                            failed += passed ? 0 : 1;
                        };
                        MainWindowProbe main(window);
                        ocam::gui::SketchEditor* editor = main.newSketch();
                        if (!editor) {
                            std::fprintf(stderr, "Setup > New Sketch opened no sketch mode\n");
                            QApplication::exit(1);
                            return;
                        }
                        QApplication::processEvents();
                        SketchEditorProbe sk(*editor);
                        sk.draw("rectangle", {{0, 0}, {60, 30}});
                        check("a rectangle: four lines, level and upright",
                              sk.sketch().entities.size() == 8 &&
                                  sk.sketch().constraints.size() == 4 && sk.status().dof == 4);
                        sk.click({0, 0});
                        sk.relation(K::Fix);
                        sk.click({30, 0});
                        sk.dimension(80.0);
                        sk.click({80, 15});
                        sk.dimension(40.0);
                        const auto at = [&](double x, double y) {
                            for (const auto& e : sk.sketch().entities) {
                                if (e.shape == ocam::document::SketchShape::Point &&
                                    (e.at - ocam::Vec2(x, y)).norm() < 1e-6) {
                                    return true;
                                }
                            }
                            return false;
                        };
                        check("fixed and dimensioned: fully constrained, 80 x 40",
                              sk.status().dof == 0 && at(80, 40) &&
                                  sk.statusText().startsWith(QStringLiteral("Fully constrained")));
                        sk.draw("circle", {{40, 20}, {50, 20}});
                        const auto profiles = ocam::document::sketchProfiles(sk.sketch(), 1e-3);
                        check("a circle in it is an island of the profile",
                              profiles.regions.size() == 1 &&
                                  profiles.regions.front().holes.size() == 1);
                        sk.drag({40, 20}, {45, 22});
                        check("a free point follows the mouse", at(45, 22));
                        sk.undo();
                        check("undo puts it back", at(40, 20) && !at(45, 22));
                        sk.redo();
                        check("redo moves it again", at(45, 22));
                        sk.click({40, 0});
                        sk.dimension(50.0);
                        check("a conflicting length is found", !sk.status().conflicting.empty());
                        sk.undo();
                        window.grab().save(parser.value(sketchTest));
                        const auto* doc = main.document();
                        const std::size_t sketches = doc->project().sketches.size();
                        sk.finish(true);
                        QApplication::processEvents();
                        const auto& stored = doc->project().sketches;
                        check("Finish Sketch stores it as one undo step",
                              stored.size() == sketches && !stored.empty() &&
                                  stored.back().entities.size() == 10 &&
                                  stored.back().constraints.size() == 7 &&
                                  doc->undoLabel().rfind("Edit sketch", 0) == 0);
                        QApplication::exit(failed == 0 ? 0 : 1);
                        return;
                    }
                    if (parser.isSet(turretStationWrapTest)) {
                        // The turret window's station, stepped as the turret indexes: past the
                        // last station to 1, below 1 to the last (#47).
                        namespace doc = ocam::document;
                        ocam::gui::TurretWindow* turret = openTurretWindow(window);
                        auto* box = turret ? turret->findChild<QSpinBox*>(
                                                 QStringLiteral("turretPreviewStation"))
                                           : nullptr;
                        if (!box) {
                            std::fprintf(stderr, "the turret window or its station did not open\n");
                            QApplication::exit(1);
                            return;
                        }
                        const auto& project = MainWindowProbe(window).document()->project();
                        const int stations =
                            doc::machineFor(project, project.setups.front()).toolCapacity;
                        int failed = 0;
                        const auto check = [&](const char* what, bool passed) {
                            std::printf("%s: %s\n", what, passed ? "ok" : "WRONG");
                            std::fflush(stdout);
                            failed += passed ? 0 : 1;
                        };
                        const auto settle = [] {
                            for (int i = 0; i < 10; ++i) {
                                QApplication::processEvents();
                            }
                        };
                        const int last = box->maximum();
                        const auto at = [&](int station) {
                            settle();
                            const int shown = TurretPreviewProbe(*turret->preview()).station();
                            std::printf("  box %d, preview %d (want %d)\n", box->value(), shown,
                                        station);
                            return box->value() == station && shown == station;
                        };
                        std::printf("stations %d, box 1..%d\n", stations, last);
                        check("the box runs from 1 to the turret's last station",
                              stations > 1 && box->minimum() == 1 && last == stations);
                        box->setValue(last);
                        check("on the last station", at(last));
                        box->stepUp();
                        check("up from the last station: station 1", at(1));
                        box->stepDown();
                        check("down from station 1: the last station", at(last));
                        const auto key = [&](int k) {
                            QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
                            QApplication::sendEvent(box, &press);
                            QKeyEvent release(QEvent::KeyRelease, k, Qt::NoModifier);
                            QApplication::sendEvent(box, &release);
                        };
                        key(Qt::Key_Up);
                        check("the Up key from the last station: station 1", at(1));
                        key(Qt::Key_Down);
                        check("the Down key from station 1: the last station", at(last));
                        box->setValue(1);
                        // The wheel turns a field only once it has the focus (WheelGuard), as
                        // after a click in it. Other tests' windows on the display can take the
                        // activation whenever events are handled: the wheel goes in as soon as
                        // the box has the focus, no event handled in between.
                        const bool focused = ocam::gui::test::takeFocus(box, Qt::MouseFocusReason);
                        std::printf("  focus on the box: %s\n", focused ? "yes" : "no");
                        const QPointF middle(box->width() / 2.0, box->height() / 2.0);
                        QWheelEvent wheel(middle, box->mapToGlobal(middle), QPoint(),
                                          QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                                          Qt::NoScrollPhase, false);
                        QApplication::sendEvent(box, &wheel);
                        check("the wheel down from station 1: the last station", at(last));
                        // Typed, a number out of range is refused as before.
                        // (its line edit's validator: the spin box's own, as typing meets it)
                        const auto* edit = box->findChild<QLineEdit*>();
                        const QValidator* validator = edit ? edit->validator() : nullptr;
                        const auto typed = [&](int n) {
                            if (!validator) {
                                return QValidator::Acceptable;
                            }
                            QString text = QString::number(n);
                            int pos = static_cast<int>(text.size());
                            return validator->validate(text, pos);
                        };
                        check("a number past the last station typed is refused",
                              typed(last + 1) != QValidator::Acceptable);
                        check("0 typed is refused", typed(0) != QValidator::Acceptable);
                        check("a station typed is taken", typed(last) == QValidator::Acceptable);
                        std::printf("turret station wrap test: %s\n",
                                    failed == 0 ? "all ok" : "WRONG");
                        std::fflush(stdout);
                        QApplication::exit(failed == 0 ? 0 : 1);
                        return;
                    }
                    if (parser.isSet(turretPreviewTest)) {
                        // The turret preview beside the setup page: opened from the turret
                        // section, following the row chosen in the table and the project, its
                        // station turned to the work.
                        namespace doc = ocam::document;
                        if (!parser.isSet(fittingsFolder)) {
                            std::fprintf(stderr, "--turret-preview-test needs --fittings-folder\n");
                            QApplication::exit(2);
                            return;
                        }
                        const std::filesystem::path library(
                            parser.value(fittingsFolder).toStdU16String());
                        std::filesystem::remove_all(library);
                        std::filesystem::create_directories(library);
                        auto* changing =
                            const_cast<doc::Document*>(MainWindowProbe(window).document());
                        doc::FittingPackage holder = doc::builtinFittings()[0];
                        holder.builtin = false;
                        holder.fitting.id = ocam::Uuid::generate();
                        holder.fitting.name = "OD holder (test)";
                        changing->useFitting(holder);
                        const auto& project = [&]() -> const doc::Project& {
                            return MainWindowProbe(window).document()->project();
                        };
                        // The stations that hold a tool, by the project.
                        std::vector<int> withTools;
                        for (const auto& s :
                             doc::turretLoad(*MainWindowProbe(window).document(),
                                             project().setups.front(),
                                             doc::machineFor(project(), project().setups.front()))
                                 .stations) {
                            withTools.push_back(s.station);
                        }
                        if (withTools.size() < 2) {
                            std::fprintf(stderr, "the project needs two tools in its turret\n");
                            QApplication::exit(2);
                            return;
                        }
                        const int first = withTools[0];
                        const int second = withTools[1];
                        ::ocam::test::edit(*changing).modify("Block", [&](doc::Project& p) {
                            p.setups.front().turretBlocks.push_back({first, holder.fitting.id});
                        });
                        const auto settle = [] {
                            for (int i = 0; i < 20; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(5);
                            }
                        };
                        settle();
                        int failed = 0;
                        const auto check = [&](const char* what, bool passed) {
                            std::printf("%s: %s\n", what, passed ? "ok" : "WRONG");
                            std::fflush(stdout);
                            failed += passed ? 0 : 1;
                        };
                        auto* turret = window.findChild<ocam::gui::TurretWindow*>();
                        check("the turret window waits to be asked for",
                              turret && !turret->isVisible() &&
                                  window.findChild<QToolButton*>(
                                      QStringLiteral("setupStationRow1")) == nullptr);
                        // The setup page says what is on the stations.
                        auto* summary =
                            window.findChild<QLabel*>(QStringLiteral("setupTurretSummary"));
                        if (auto* head = window.findChild<QToolButton*>(
                                QStringLiteral("sectionHead_turret"))) {
                            if (!head->isChecked()) {
                                head->click();
                            }
                            settle();
                            summary =
                                window.findChild<QLabel*>(QStringLiteral("setupTurretSummary"));
                        }
                        std::printf("summary: %s\n",
                                    summary ? qPrintable(summary->text()) : "(none)");
                        check("the setup page sums up the stations",
                              summary &&
                                  summary->text().contains(QStringLiteral("%1: ").arg(first)));
                        if (!turret || openTurretWindow(window) != turret) {
                            check("the turret window opens from the setup page", false);
                            QApplication::exit(6);
                            return;
                        }
                        auto* preview = turret->preview();
                        auto* turretPanel = turret->panel();
                        const auto has = [](const std::vector<std::string>& names,
                                            const std::string& start) {
                            return std::any_of(
                                names.begin(), names.end(),
                                [&](const std::string& n) { return n.rfind(start, 0) == 0; });
                        };
                        const auto print = [&](const char* when) {
                            const auto& at = TurretPreviewProbe(*preview).position();
                            std::printf("%s: station %d, X %.3f Z %.3f T %.4f; %s\n", when,
                                        TurretPreviewProbe(*preview).station(), at.linear.x(),
                                        at.linear.z(), at.t,
                                        TurretPreviewProbe(*preview).note().toUtf8().constData());
                            std::string lit;
                            for (const auto& n : TurretPreviewProbe(*preview).highlightedParts()) {
                                lit += " [" + n + "]";
                            }
                            std::printf("  highlighted:%s\n", lit.c_str());
                            std::fflush(stdout);
                        };
                        const auto reaches = [&] {
                            const auto tip = TurretPreviewProbe(*preview).tipNow();
                            const auto work = TurretPreviewProbe(*preview).workPoint();
                            if (tip && work) {
                                std::printf("  tip %.4f %.4f %.4f, work %.4f %.4f %.4f\n", tip->x(),
                                            tip->y(), tip->z(), work->x(), work->y(), work->z());
                            }
                            return tip && work && (*tip - *work).norm() < 1e-3;
                        };
                        const auto row = [&](int station) {
                            return window.findChild<QToolButton*>(
                                QStringLiteral("setupStationRow%1").arg(station));
                        };
                        // The row chosen in the window's table.
                        if (QToolButton* r = row(first)) {
                            r->click();
                        }
                        for (int i = 0; i < 30; ++i) {
                            settle();
                        }
                        print("opened");
                        const std::string firstTool =
                            QStringLiteral("T%1").arg(first, 2, 10, QLatin1Char('0')).toStdString();
                        const std::string secondTool = QStringLiteral("T%1")
                                                           .arg(second, 2, 10, QLatin1Char('0'))
                                                           .toStdString();
                        const std::string firstBlock =
                            QStringLiteral("Station %1 block").arg(first).toStdString();
                        check("the preview shows beside the table, on the row chosen",
                              turret->isVisible() && preview->isVisible() &&
                                  !TurretPreviewProbe(*preview).shownParts().empty() &&
                                  TurretPreviewProbe(*preview).station() == first);
                        check(
                            "its station's block highlighted, its tool not, nothing else",
                            has(TurretPreviewProbe(*preview).highlightedParts(), firstBlock) &&
                                !has(TurretPreviewProbe(*preview).highlightedParts(), firstTool) &&
                                has(TurretPreviewProbe(*preview).shownParts(), firstTool) &&
                                !has(TurretPreviewProbe(*preview).highlightedParts(), secondTool));
                        // The tool in its own colours: what cuts gold, the rest black.
                        int toolParts = 0;
                        bool coloured = true;
                        for (const auto& [name, colour] :
                             TurretPreviewProbe(*preview).partColours()) {
                            if (name.rfind(firstTool, 0) != 0) {
                                continue;
                            }
                            ++toolParts;
                            const bool cuts =
                                name.ends_with(", insert") || name.ends_with(", tool");
                            coloured = coloured && colour == (cuts ? 0xD4A82Au : 0x26282Bu);
                            std::printf("  %s: %06X\n", name.c_str(), colour);
                        }
                        check("the tool black, what cuts gold", toolParts > 0 && coloured);
                        const auto& machine = doc::machineFor(project(), project().setups.front());
                        check("the turret turned to it",
                              std::abs(TurretPreviewProbe(*preview).position().t -
                                       ocam::machine::stationAngle(machine, first)) < 1e-9);
                        check("its tool at the work", reaches());
                        QString file;
                        if (parser.isSet(screenshotWindow)) {
                            file = parser.value(screenshotWindow);
                            QString view = file;
                            view.insert(view.lastIndexOf(QLatin1Char('.')),
                                        QStringLiteral("_preview"));
                            OcctViewProbe(*TurretPreviewProbe(*preview).view()).dumpImage(view);
                        }
                        // Another row chosen in the table: the preview follows.
                        if (QToolButton* r = row(second)) {
                            r->click();
                        }
                        settle();
                        print("second row");
                        check(
                            "a row chosen in the table chooses the station",
                            TurretPreviewProbe(*preview).station() == second &&
                                !has(TurretPreviewProbe(*preview).highlightedParts(), secondTool) &&
                                !has(TurretPreviewProbe(*preview).highlightedParts(), firstBlock) &&
                                std::abs(TurretPreviewProbe(*preview).position().t -
                                         ocam::machine::stationAngle(machine, second)) < 1e-9 &&
                                reaches());
                        // The preview's own station: the table marks its row.
                        if (auto* box = preview->findChild<QSpinBox*>(
                                QStringLiteral("turretPreviewStation"))) {
                            box->setValue(first);
                        }
                        settle();
                        check("a station chosen in the preview marks its row",
                              PropertyPanelProbe(*turretPanel).turretStation() == first &&
                                  row(first) && row(first)->isChecked() &&
                                  !row(second)->isChecked());
                        // At home: the axes at zero, the turret still on the station.
                        TurretPreviewProbe(*preview).setAtWork(false);
                        settle();
                        print("at home");
                        check("at home",
                              TurretPreviewProbe(*preview).position().linear.norm() < 1e-9 &&
                                  std::abs(TurretPreviewProbe(*preview).position().t -
                                           ocam::machine::stationAngle(machine, first)) < 1e-9);
                        TurretPreviewProbe(*preview).setAtWork(true);
                        // Only what is near the work.
                        const std::size_t all = TurretPreviewProbe(*preview).shownParts().size();
                        if (auto* whole = preview->findChild<QCheckBox*>(
                                QStringLiteral("turretPreviewWholeMachine"))) {
                            whole->setChecked(false);
                        }
                        settle();
                        std::string nearby;
                        for (const auto& n : TurretPreviewProbe(*preview).shownParts()) {
                            nearby += " [" + n + "]";
                        }
                        std::printf("near the work:%s\n", nearby.c_str());
                        check("Whole machine off leaves the turret, the spindle and the work",
                              TurretPreviewProbe(*preview).shownParts().size() < all &&
                                  has(TurretPreviewProbe(*preview).shownParts(), firstBlock) &&
                                  has(TurretPreviewProbe(*preview).shownParts(), "Stock"));
                        if (auto* whole = preview->findChild<QCheckBox*>(
                                QStringLiteral("turretPreviewWholeMachine"))) {
                            whole->setChecked(true);
                        }
                        settle();
                        // The enclosure hidden: the rest of the machine stays, and the choice
                        // is remembered.
                        {
                            auto* enclosure = preview->findChild<QCheckBox*>(
                                QStringLiteral("turretPreviewEnclosure"));
                            const bool walls =
                                has(TurretPreviewProbe(*preview).shownParts(), "Enclosure, ");
                            if (enclosure) {
                                enclosure->setChecked(false);
                            }
                            settle();
                            std::string without;
                            for (const auto& n : TurretPreviewProbe(*preview).shownParts()) {
                                without += " [" + n + "]";
                            }
                            std::printf("enclosure off:%s\n", without.c_str());
                            check("Enclosure off hides its walls and keeps the rest of the machine",
                                  enclosure && walls &&
                                      !has(TurretPreviewProbe(*preview).shownParts(),
                                           "Enclosure, ") &&
                                      has(TurretPreviewProbe(*preview).shownParts(), "Turret") &&
                                      has(TurretPreviewProbe(*preview).shownParts(), "Headstock") &&
                                      !QSettings()
                                           .value(QStringLiteral("turretPreviewEnclosure"), true)
                                           .toBool());
                            if (enclosure) {
                                enclosure->setChecked(true);
                            }
                        }
                        // The project changes: a block on the second station shows at once.
                        ::ocam::test::edit(*changing).modify("Block", [&](doc::Project& p) {
                            p.setups.front().turretBlocks.push_back({second, holder.fitting.id});
                        });
                        for (int i = 0; i < 10; ++i) {
                            settle();
                        }
                        preview->setStation(second);
                        settle();
                        print("block added");
                        check("a block put on a station shows on it",
                              has(TurretPreviewProbe(*preview).highlightedParts(),
                                  QStringLiteral("Station %1 block").arg(second).toStdString()));
                        // Closed and opened again, on other stations: the view draws each time,
                        // with one note under it (the maintainer: reopened, the preview was a
                        // white box with the notes painted over each other).
                        {
                            const QTemporaryDir shots;
                            const auto draws = [&](const QString& name) {
                                const QString path = shots.filePath(name);
                                if (!OcctViewProbe(*TurretPreviewProbe(*preview).view())
                                         .dumpImage(path)) {
                                    return false;
                                }
                                const QImage image(path);
                                std::set<QRgb> colours;
                                for (int y = 0; y < image.height(); y += 7) {
                                    for (int x = 0; x < image.width(); x += 7) {
                                        colours.insert(image.pixel(x, y));
                                    }
                                }
                                std::printf("  %s: %dx%d, %zu colours\n", qPrintable(name),
                                            image.width(), image.height(), colours.size());
                                return colours.size() > 20;
                            };
                            const auto handle = [&] {
                                return static_cast<unsigned long long>(
                                    TurretPreviewProbe(*preview).view()->winId());
                            };
                            const unsigned long long before = handle();
                            bool everyTime = true;
                            for (int round = 0; round < 3; ++round) {
                                turret->close();
                                settle();
                                const bool closed = !turret->isVisible();
                                const bool reopened = openTurretWindow(window) == turret;
                                if (QToolButton* r = row(round % 2 == 0 ? second : first)) {
                                    r->click();
                                }
                                for (int i = 0; i < 20; ++i) {
                                    settle();
                                }
                                std::printf("reopened %d: view handle %llx (first %llx), %s\n",
                                            round + 1, handle(), before,
                                            OcctViewProbe(*TurretPreviewProbe(*preview).view())
                                                    .drawsIntoItsWindow()
                                                ? "drawn into"
                                                : "NOT drawn into");
                                everyTime = everyTime && closed && reopened &&
                                            OcctViewProbe(*TurretPreviewProbe(*preview).view())
                                                .drawsIntoItsWindow() &&
                                            handle() == before &&
                                            draws(QStringLiteral("reopen%1.png").arg(round));
                            }
                            check("closed and opened again, the preview draws each time",
                                  everyTime);
                            check(
                                "one note under the preview",
                                preview->findChildren<QLabel*>(QStringLiteral("turretPreviewNote"))
                                        .size() == 1);
                        }
                        std::printf("turret preview test: %s\n", failed == 0 ? "all ok" : "WRONG");
                        std::fflush(stdout);
                        if (!file.isEmpty()) {
                            preview->setStation(first);
                            // The turret table beside the preview.
                            if (QToolButton* r = row(first)) {
                                for (QWidget* w = r->parentWidget(); w; w = w->parentWidget()) {
                                    if (auto* area = qobject_cast<QScrollArea*>(w)) {
                                        area->ensureWidgetVisible(r, 0, 200);
                                        break;
                                    }
                                }
                            }
                            for (int i = 0; i < 10; ++i) {
                                settle();
                            }
                            turret->grab().save(file);
                        }
                        QApplication::exit(failed == 0 ? 0 : 6);
                        return;
                    }
                    if (parser.isSet(stationToolsTest)) {
                        // The turret set up as on a turret whose odd stations take only milling
                        // units (DL-0068), its blocks in a throwaway library: an OD holder put
                        // under a turning tool, a milling unit given a drill, by clicking in the
                        // lists' pop-ups as a user would.
                        namespace doc = ocam::document;
                        if (!parser.isSet(fittingsFolder)) {
                            // It empties the library folder: never the user's.
                            std::fprintf(stderr, "--station-tools-test needs --fittings-folder\n");
                            QApplication::exit(2);
                            return;
                        }
                        const std::filesystem::path library(
                            parser.value(fittingsFolder).toStdU16String());
                        std::filesystem::remove_all(library);
                        std::filesystem::create_directories(library);
                        doc::FittingPackage holder = doc::builtinFittings()[0];
                        holder.builtin = false;
                        holder.fitting.id = ocam::Uuid::generate();
                        holder.fitting.name = "OD holder (test)";
                        holder.fitting.mountType = "Bolt-on";
                        doc::saveFitting(library, holder);
                        doc::FittingPackage unit = doc::builtinFittings()[1];
                        unit.builtin = false;
                        unit.fitting.id = ocam::Uuid::generate();
                        unit.fitting.name = "Milling unit (test)";
                        unit.fitting.mountType = "Unit";
                        doc::saveFitting(library, unit);
                        // A driven holder, which takes live tools only (#278).
                        doc::FittingPackage driven = unit;
                        driven.fitting.id = ocam::Uuid::generate();
                        driven.fitting.name = "Live unit (test)";
                        driven.fitting.driven = true;
                        doc::saveFitting(library, driven);
                        // A name longer than the panel's lists are wide.
                        doc::FittingPackage longNamed = holder;
                        longNamed.fitting.id = ocam::Uuid::generate();
                        longNamed.fitting.name =
                            "JBH2 - Bolt-on OD and face holder, double, long reach (test)";
                        doc::saveFitting(library, longNamed);
                        auto* changing =
                            const_cast<doc::Document*>(MainWindowProbe(window).document());
                        ::ocam::test::edit(*changing).modify("Stations", [&](doc::Project& p) {
                            doc::Setup& st = p.setups.front();
                            ocam::machine::Machine m = doc::machineFor(p, st);
                            m.id += "-stations-test";
                            m.lathe->turret.blockMounts = {"Bolt-on"};
                            m.lathe->turret.stationMounts = {{{1, 3, 5, 7, 9, 11}, {"Unit"}}};
                            st.machine = m.id;
                            p.machines.push_back(std::move(m));
                        });
                        const auto settle = [] {
                            for (int i = 0; i < 5; ++i) {
                                QApplication::processEvents();
                            }
                        };
                        settle();
                        if (!openTurretWindow(window)) {
                            std::fprintf(stderr, "the turret window did not open\n");
                            QApplication::exit(1);
                            return;
                        }
                        settle();
                        const auto& project = [&]() -> const doc::Project& {
                            return MainWindowProbe(window).document()->project();
                        };
                        const auto numberOf = [&](const char* name) {
                            for (const auto& t : project().tools.tools) {
                                if (t.name == name) {
                                    return t.number;
                                }
                            }
                            return -1;
                        };
                        const auto blockOn = [&](int station) -> std::string {
                            for (const auto& b : project().setups.front().turretBlocks) {
                                if (b.station == station) {
                                    const auto* f = project().findFitting(b.block);
                                    return f ? f->name : "?";
                                }
                            }
                            return "";
                        };
                        const auto list = [&](const char* kind, int station) {
                            return window.findChild<QComboBox*>(QStringLiteral("setupStation%1%2")
                                                                    .arg(QLatin1String(kind))
                                                                    .arg(station));
                        };
                        const auto items = [](QComboBox* box) {
                            QStringList all;
                            for (int i = 0; box && i < box->count(); ++i) {
                                all << box->itemText(i);
                            }
                            return all.join(QStringLiteral(" | "));
                        };
                        const auto click = [](QComboBox* box, const QString& text) {
                            return chooseInPopup(box, text);
                        };
                        int failed = 0;
                        const auto check = [&](const char* what, bool passed) {
                            std::printf("%s: %s\n", what, passed ? "ok" : "WRONG");
                            std::fflush(stdout);
                            failed += passed ? 0 : 1;
                        };
                        std::printf("station 1 blocks: %s\nstation 1 tools: %s\n",
                                    items(list("Block", 1)).toUtf8().constData(),
                                    items(list("Tool", 1)).toUtf8().constData());
                        check("the tool's row holds no number box",
                              window.findChild<QWidget*>(QStringLiteral("setupTurretTable")) &&
                                  window.findChild<QWidget*>(QStringLiteral("setupTurretTable"))
                                      ->findChildren<QSpinBox*>()
                                      .isEmpty());
                        // T1, a turning tool, on station 1: a station for milling units only.
                        check("station 1 shows its tool and offers no holder",
                              list("Tool", 1) &&
                                  list("Tool", 1)->currentText().contains(QStringLiteral("CNMG")) &&
                                  list("Block", 1)
                                          ->findText(QStringLiteral("OD holder"),
                                                     Qt::MatchContains) < 0);
                        // The library's blocks under a heading, each name first and whole in
                        // the open list, however narrow the list is.
                        if (QComboBox* two = list("Block", 2)) {
                            const int first = libraryEntry(two);
                            const int heading = first - 1;
                            const QString longName = QStringLiteral(
                                "JBH2 - Bolt-on OD and face holder, double, long reach (test)");
                            const int at = two->findText(longName);
                            check("the library's blocks under a heading",
                                  first > 0 && ocam::gui::isListHeading(two, heading) &&
                                      !(two->model()->flags(two->model()->index(heading, 0)) &
                                        Qt::ItemIsEnabled) &&
                                      at >= first);
                            two->showPopup();
                            settle();
                            // Its width, as the pop-up opened: off the screen on Windows
                            // (--quiet-windows) it does not stay open.
                            QWidget* popup = two->view()->window();
                            const int needs =
                                two->view()->fontMetrics().horizontalAdvance(longName);
                            std::printf("block list %d px wide, open %d px (%s), the long name "
                                        "%d px, cut %s\n",
                                        two->width(), popup->width(),
                                        popup->isVisible() ? "shown" : "not shown", needs,
                                        two->view()->textElideMode() == Qt::ElideRight
                                            ? "at the end"
                                            : "elsewhere");
                            check("the open list shows the long name whole",
                                  popup->width() > needs &&
                                      two->view()->textElideMode() == Qt::ElideRight);
                            check("the closed list narrower than the name (what is checked)",
                                  two->width() < needs);
                            if (parser.isSet(screenshotWindow)) {
                                QString file = parser.value(screenshotWindow);
                                file.insert(file.lastIndexOf(QLatin1Char('.')),
                                            QStringLiteral("_list"));
                                popup->grab().save(file);
                            }
                            two->hidePopup();
                            settle();
                        }
                        check("the turning tool put on station 2",
                              click(list("Tool", 2), QStringLiteral("CNMG")) &&
                                  numberOf("CNMG 120404") == 2);
                        // The block from the library: the project takes the fitting with it.
                        const doc::Project beforeBlock = project();
                        check("the OD holder put under it",
                              click(list("Block", 2), QStringLiteral("OD holder")) &&
                                  blockOn(2) == "OD holder (test)" &&
                                  list("Tool", 2)->currentText().contains(QStringLiteral("CNMG")));
                        check("Undo and Redo of the block are exact",
                              undoesExactly(window, beforeBlock));
                        settle();
                        const auto load = [&] {
                            return doc::turretLoad(
                                *MainWindowProbe(window).document(), project().setups.front(),
                                doc::machineFor(project(), project().setups.front()));
                        };
                        const auto heldBy = [&](int station) -> std::string {
                            for (const auto& s : load().stations) {
                                if (s.station == station && s.block) {
                                    const auto* f = project().findFitting(*s.block);
                                    return s.name + " in " + (f ? f->name : "?");
                                }
                            }
                            return "";
                        };
                        check("the turning tool sits in the holder",
                              heldBy(2) == "CNMG 120404 in OD holder (test)");
                        check("a milling unit put on station 3",
                              click(list("Block", 3), QStringLiteral("Milling unit")) &&
                                  blockOn(3) == "Milling unit (test)");
                        check("the drill put in it",
                              click(list("Tool", 3), QStringLiteral("Drill 16")) &&
                                  numberOf("Drill 16") == 3 &&
                                  heldBy(3) == "Drill 16 in Milling unit (test)");
                        // The turning tool to station 3: the drill takes its old number.
                        check("two tools swapped", click(list("Tool", 3), QStringLiteral("CNMG")) &&
                                                       numberOf("CNMG 120404") == 3 &&
                                                       numberOf("Drill 16") == 2);
                        // A tool an operation uses can go to another station, not out.
                        click(list("Tool", 3), QStringLiteral("(no tool)"));
                        check("a used tool not taken out", numberOf("CNMG 120404") == 3);
                        check("one undo step each",
                              MainWindowProbe(window).document()->undoLabel() ==
                                  "Put a tool on a station");
                        // A driven holder on station 5 offers live tools only: the static
                        // drill and the turning tools are left out, and the list says so.
                        check("a driven holder put on station 5",
                              click(list("Block", 5), QStringLiteral("Live unit")) &&
                                  blockOn(5) == "Live unit (test)");
                        settle();
                        std::printf("station 5 tools: %s\n",
                                    items(list("Tool", 5)).toUtf8().constData());
                        check("it offers no static tool",
                              list("Tool", 5) &&
                                  list("Tool", 5)->findText(QStringLiteral("Drill 16"),
                                                            Qt::MatchContains) < 0 &&
                                  list("Tool", 5)->findText(QStringLiteral("CNMG"),
                                                            Qt::MatchContains) < 0);
                        ::ocam::test::edit(*changing).modify("Live drill", [&](doc::Project& p) {
                            for (auto& t : p.tools.tools) {
                                if (t.name == "Drill 16") {
                                    t.live = true;
                                }
                            }
                        });
                        settle();
                        check("the drill made live is offered there",
                              list("Tool", 5) &&
                                  list("Tool", 5)->findText(QStringLiteral("Drill 16"),
                                                            Qt::MatchContains) >= 0);
                        std::printf("station tools test: %s\n", failed == 0 ? "all ok" : "WRONG");
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            for (int i = 0; i < 50; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(10);
                            }
                            if (auto* rows = window.findChild<QWidget*>(
                                    QStringLiteral("setupTurretTable"))) {
                                for (QWidget* w = rows->parentWidget(); w; w = w->parentWidget()) {
                                    if (auto* area = qobject_cast<QScrollArea*>(w)) {
                                        area->ensureWidgetVisible(rows, 0, 0);
                                        break;
                                    }
                                }
                                QApplication::processEvents();
                            }
                            window.grab().save(parser.value(screenshotWindow));
                        }
                        QApplication::exit(failed == 0 ? 0 : 6);
                        return;
                    }
                    if (parser.isSet(turretEditTest)) {
                        // The turret's window, from the setup page, as a user would open it.
                        if (!openTurretWindow(window)) {
                            std::fprintf(stderr, "the turret window did not open\n");
                            QApplication::exit(1);
                            return;
                        }
                        // Finds the page's widgets again after each change: it is rebuilt.
                        const auto table = [&] {
                            auto* found =
                                window.findChild<QWidget*>(QStringLiteral("setupTurretTable"));
                            if (!found) {
                                std::fprintf(stderr, "no turret on the setup page\n");
                                QApplication::exit(1);
                            }
                            return found;
                        };
                        const auto report = [&](const char* what) {
                            const auto& project = MainWindowProbe(window).document()->project();
                            std::printf("%s:", what);
                            for (const auto& entry : project.setups.front().turret) {
                                const auto* tool = project.tools.findTool(entry.tool);
                                std::printf(" T%d%s", tool ? tool->number : 0,
                                            entry.tip ? "(tip)" : "");
                            }
                            std::printf(" | blocks %zu, fittings %zu, centre %s",
                                        project.setups.front().turretBlocks.size(),
                                        project.fittings.size(),
                                        project.setups.front().tailstock &&
                                                project.setups.front().tailstock->centre
                                            ? "fitted"
                                            : "none");
                            std::printf(" | tools:");
                            for (const auto& tool : project.tools.tools) {
                                std::printf(" %d", tool.number);
                            }
                            std::printf("\n");
                            std::fflush(stdout);
                        };
                        report("start");
                        auto* add = window.findChild<QComboBox*>(QStringLiteral("setupTurretAdd"));
                        const QVariant rider =
                            add && add->count() > 1 ? add->itemData(1) : QVariant();
                        if (add && add->count() > 1) {
                            add->setCurrentIndex(1);
                            add->activated(1);
                            QApplication::processEvents();
                        }
                        report("added");
                        // The tool that rides along, put on station 9 from that station's list.
                        if (auto* nine = table()->findChild<QComboBox*>(
                                QStringLiteral("setupStationTool9"))) {
                            const int i = rider.isValid() ? nine->findData(rider) : -1;
                            if (i >= 0) {
                                nine->setCurrentIndex(i);
                                nine->activated(i);
                                QApplication::processEvents();
                            }
                        }
                        report("station");
                        const auto tips = table()->findChildren<ocam::gui::LengthSpinBox*>();
                        if (!tips.empty()) {
                            tips.front()->setMm(200.0);
                            QApplication::processEvents();
                        }
                        report("tip");
                        const auto buttons = table()->findChildren<QPushButton*>();
                        if (!buttons.isEmpty()) {
                            buttons.front()->click();
                            QApplication::processEvents();
                        }
                        report("reset");
                        // A block from the library on the first station, the tailstock's centre.
                        for (QComboBox* box : table()->findChildren<QComboBox*>()) {
                            const int library = libraryEntry(box);
                            if (library >= 0) {
                                box->setCurrentIndex(library);
                                box->activated(library);
                                QApplication::processEvents();
                                break;
                            }
                        }
                        report("block");
                        if (auto* centre = window.findChild<QComboBox*>(
                                QStringLiteral("setupTailstockCentre"))) {
                            const int library = libraryEntry(centre);
                            if (library >= 0) {
                                centre->setCurrentIndex(library);
                                centre->activated(library);
                                QApplication::processEvents();
                            }
                        }
                        report("centre");
                        const auto& before = MainWindowProbe(window).document()->project();
                        const bool centreOk = before.setups.front().turretBlocks.size() == 1 &&
                                              before.fittings.size() == 2 &&
                                              before.setups.front().tailstock &&
                                              before.setups.front().tailstock->centre;
                        // A machine whose station 2 takes only milling units (DL-0068).
                        namespace doc = ocam::document;
                        doc::FittingPackage unit = doc::builtinFittings()[1];
                        unit.builtin = false;
                        unit.fitting.id = ocam::Uuid::generate();
                        unit.fitting.name = "Milling unit (test)";
                        unit.fitting.mountType = "Unit";
                        // The window follows the document's listeners; the test changes it.
                        auto* changing =
                            const_cast<doc::Document*>(MainWindowProbe(window).document());
                        changing->useFitting(unit);
                        ::ocam::test::edit(*changing).modify("Station test", [&](doc::Project& p) {
                            doc::Setup& st = p.setups.front();
                            ocam::machine::Machine m = doc::machineFor(p, st);
                            m.id += "-station-test";
                            m.lathe->turret.stationMounts = {{{2}, {"Unit"}}};
                            st.machine = m.id;
                            p.machines.push_back(std::move(m));
                        });
                        QApplication::processEvents();
                        bool stationOk = false;
                        if (auto* two = window.findChild<QComboBox*>(
                                QStringLiteral("setupStationBlock2"))) {
                            QStringList items;
                            for (int i = 0; i < two->count(); ++i) {
                                items << two->itemText(i);
                            }
                            std::printf("station 2 offers: %s\n",
                                        items.join(QStringLiteral(" | ")).toUtf8().constData());
                            stationOk = two->findText(QStringLiteral("Milling unit (test)")) >= 0 &&
                                        libraryEntry(two) < 0 &&
                                        anyToolTipHolds(two, QStringLiteral("it takes Unit"));
                            const int i = two->findText(QStringLiteral("Milling unit (test)"));
                            if (i >= 0) {
                                two->setCurrentIndex(i);
                                two->activated(i);
                                QApplication::processEvents();
                            }
                            const auto& blocks = MainWindowProbe(window)
                                                     .document()
                                                     ->project()
                                                     .setups.front()
                                                     .turretBlocks;
                            stationOk =
                                stationOk && std::any_of(blocks.begin(), blocks.end(),
                                                         [&](const doc::StationBlock& b) {
                                                             return b.station == 2 &&
                                                                    b.block == unit.fitting.id;
                                                         });
                        }
                        bool otherOk = false;
                        if (auto* one = window.findChild<QComboBox*>(
                                QStringLiteral("setupStationBlock1"))) {
                            otherOk = one->findText(QStringLiteral("Milling unit (test)")) < 0;
                        }
                        report("station");
                        std::printf("station test: centre %s, station 2 %s, station 1 %s\n",
                                    centreOk ? "ok" : "WRONG", stationOk ? "ok" : "WRONG",
                                    otherOk ? "ok" : "WRONG");
                        std::fflush(stdout);
                        if (parser.isSet(screenshotWindow)) {
                            // The page is rebuilt after the last change: let it, and show the
                            // turret's rows.
                            for (int i = 0; i < 50; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(10);
                            }
                            if (auto* rows = window.findChild<QWidget*>(
                                    QStringLiteral("setupStationBlock2"))) {
                                for (QWidget* w = rows->parentWidget(); w; w = w->parentWidget()) {
                                    if (auto* area = qobject_cast<QScrollArea*>(w)) {
                                        area->ensureWidgetVisible(rows, 0, 200);
                                        break;
                                    }
                                }
                                QApplication::processEvents();
                            }
                            window.grab().save(parser.value(screenshotWindow));
                        }
                        QApplication::exit(0);
                        return;
                    }
                    if (parser.isSet(stockPositionTest)) {
                        // The page is rebuilt after each change: let it, and find its widgets
                        // again.
                        const auto settle = [] {
                            for (int i = 0; i < 50; ++i) {
                                QApplication::processEvents();
                                QThread::msleep(10);
                            }
                        };
                        const auto combo = [&](const QString& name) {
                            return window.findChild<QComboBox*>(name);
                        };
                        const auto choose = [&](const QString& name, int data) {
                            QComboBox* box = combo(name);
                            const int i = box ? box->findData(data) : -1;
                            if (i >= 0) {
                                box->setCurrentIndex(i);
                                settle();
                            }
                            return i >= 0;
                        };
                        const auto stock = [&] {
                            return MainWindowProbe(window)
                                .document()
                                ->project()
                                .setups.front()
                                .stock;
                        };
                        const auto shape = [&] {
                            const auto& doc = *MainWindowProbe(window).document();
                            return doc.stockShape(doc.project().setups.front().id);
                        };
                        const auto rows = [&] {
                            QString out;
                            for (const char* a : {"X", "Y", "Z"}) {
                                out += combo(QStringLiteral("setupStockFrom") + QLatin1String(a))
                                           ? QLatin1String(a)
                                           : QLatin1String("-");
                            }
                            return out;
                        };
                        bool allOk = true;
                        const auto check = [&](const char* what, bool good) {
                            std::printf("stock position: %s: %s\n", what, good ? "ok" : "WRONG");
                            std::fflush(stdout);
                            allOk = allOk && good;
                        };
                        namespace doc = ocam::document;
                        check("no position offset from the part", rows() == QStringLiteral("---"));
                        const auto before = shape();
                        check("fixed box", choose(QStringLiteral("setupStockSize"),
                                                  static_cast<int>(doc::StockSize::Fixed)) &&
                                               stock().size == doc::StockSize::Fixed &&
                                               rows() == QStringLiteral("XYZ"));
                        auto* fromX = combo(QStringLiteral("setupStockFromX"));
                        check("Centre, From left, From right",
                              fromX && fromX->count() == 3 &&
                                  fromX->currentData().toInt() ==
                                      static_cast<int>(doc::StockSide::Centre) &&
                                  fromX->itemText(1).startsWith(QStringLiteral("From left")) &&
                                  fromX->itemText(2).startsWith(QStringLiteral("From right")));
                        check("stays where it was",
                              before && shape() &&
                                  (shape()->box.min - before->box.min).norm() < 1e-9);
                        check("from the left, where it was",
                              choose(QStringLiteral("setupStockFromX"),
                                     static_cast<int>(doc::StockSide::Min)) &&
                                  stock().position[0].side == doc::StockSide::Min &&
                                  std::abs(stock().position[0].offset - 1.0) < 1e-9 && shape() &&
                                  (shape()->box.min - before->box.min).norm() < 1e-9);
                        if (auto* offset = window.findChild<ocam::gui::LengthSpinBox*>(
                                QStringLiteral("setupStockOffsetX"))) {
                            offset->setMm(2.0);
                            settle();
                        }
                        // The part's left side at X 0: the stock's 2 left of it.
                        check("2 from the left",
                              shape() && std::abs(shape()->box.min.x() + 2.0) < 1e-9);
                        auto* around =
                            window.findChild<QLabel*>(QStringLiteral("setupStockAroundX"));
                        std::printf("beyond the part along X: %s\n",
                                    around ? around->text().toUtf8().constData() : "(none)");
                        check("beyond the part shown",
                              around && around->text().contains(QStringLiteral("left")) &&
                                  around->text().startsWith(QStringLiteral("2")));
                        check("cylinder: along its axis only",
                              choose(QStringLiteral("setupStockShape"),
                                     static_cast<int>(doc::StockKind::Cylinder)) &&
                                  stock().kind == doc::StockKind::Cylinder &&
                                  rows() == QStringLiteral("--Z"));
                        check("offset from the part: none",
                              choose(QStringLiteral("setupStockSize"),
                                     static_cast<int>(doc::StockSize::OffsetFromPart)) &&
                                  rows() == QStringLiteral("---"));
                        QApplication::exit(allOk ? 0 : 9);
                        return;
                    }
                    if (parser.isSet(wheelTest)) {
                        // A spin box of the setup page that can go up.
                        QPointer<QDoubleSpinBox> spin;
                        for (QDoubleSpinBox* s : window.findChildren<QDoubleSpinBox*>()) {
                            if (s->isVisible() && s->isEnabled() && s->value() < s->maximum()) {
                                spin = s;
                                break;
                            }
                        }
                        if (!spin) {
                            std::fprintf(stderr, "wheel test: no spin box\n");
                            QApplication::exit(9);
                            return;
                        }
                        bool changed = false;
                        QObject::connect(spin, &QDoubleSpinBox::valueChanged, &app,
                                         [&changed] { changed = true; });
                        auto turn = [&] {
                            const QPointF at(spin->rect().center());
                            QWheelEvent wheel(at, spin->mapToGlobal(at), QPoint(), QPoint(0, 120),
                                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                                              false);
                            QApplication::sendEvent(spin, &wheel);
                            QApplication::processEvents();
                        };
                        MainWindowProbe(window).view()->setFocus();
                        turn();
                        std::printf("wheel unfocused: %s\n", changed ? "changed" : "unchanged");
                        if (changed) {
                            QApplication::exit(9);
                            return;
                        }
                        window.activateWindow();
                        spin->setFocus(Qt::OtherFocusReason);
                        QApplication::processEvents();
                        if (spin && spin->hasFocus()) {
                            turn();
                            std::printf("wheel focused: %s\n", changed ? "changed" : "unchanged");
                            if (!changed) {
                                QApplication::exit(9);
                                return;
                            }
                        } else {
                            std::printf("wheel focused: not checked (no window focus)\n");
                        }
                    }
                    if (parser.isSet(pickTest)) {
                        MainWindowProbe(window).view()->snapView(V3d_Zpos, false);
                        const QString picked =
                            OcctViewProbe(*MainWindowProbe(window).view())
                                .pickAt(MainWindowProbe(window).view()->rect().center());
                        std::printf("picked: %s\n", picked.toUtf8().constData());
                        if (!picked.startsWith(QStringLiteral("Face"))) {
                            QApplication::exit(5);
                            return;
                        }
                    }
                    if (parser.isSet(screenshotSim) && parser.isSet(simLook)) {
                        MainWindowProbe(window).view()->lookFrom(simLookFrom, ocam::Vec3::UnitZ());
                        MainWindowProbe(window).view()->fitAll();
                    }
                    if (parser.isSet(screenshotSim) &&
                        !OcctViewProbe(*MainWindowProbe(window).view())
                             .dumpImage(parser.value(screenshotSim))) {
                        std::fprintf(stderr, "failed to save simulation screenshot\n");
                        QApplication::exit(4);
                        return;
                    }
                    if (parser.isSet(screenshotSim) && parser.isSet(screenshotClosedSim)) {
                        MainWindowProbe(window).simulationPanel()->closeSimulation();
                        if (!OcctViewProbe(*MainWindowProbe(window).view())
                                 .dumpImage(parser.value(screenshotClosedSim))) {
                            std::fprintf(stderr, "failed to save screenshot\n");
                            QApplication::exit(4);
                            return;
                        }
                    }
                    if (parser.isSet(screenshot) && !OcctViewProbe(*MainWindowProbe(window).view())
                                                         .dumpImage(parser.value(screenshot))) {
                        std::fprintf(stderr, "failed to save screenshot\n");
                        QApplication::exit(4);
                        return;
                    }
                    if (parser.isSet(panelSweep)) {
                        // Widths across the dock's range: the fields get the width the dock
                        // gains (never squeezed by a label taking it, as a long label did at
                        // one width), and a page wider than the dock scrolls rather than being
                        // cut off.
                        auto* dock =
                            window.findChild<QDockWidget*>(QStringLiteral("propertiesDock"));
                        auto* area = dock ? qobject_cast<QScrollArea*>(dock->widget()) : nullptr;
                        if (!area || !area->widget()) {
                            QApplication::exit(9);
                            return;
                        }
                        const QDir dir(parser.value(panelSweep));
                        QDir().mkpath(dir.absolutePath());
                        int problems = 0;
                        // About a laptop screen's height, so the page scrolls.
                        window.showNormal();
                        window.resize(window.width(), 900);
                        // A page with tabs is swept on each of them.
                        auto* tabs = area->widget()->findChild<QTabWidget*>();
                        const int tabCount = tabs ? tabs->count() : 1;
                        for (int t = 0; t < tabCount; ++t) {
                            QString name; // the tab's, in the file names
                            if (tabs) {
                                tabs->setCurrentIndex(t);
                                name = tabs->widget(t)->objectName() + QLatin1Char('_');
                            }
                            int lastField = -1;
                            int lastTabField = -1;
                            // Every 5th width, or every 10th on each tab of a page with tabs
                            // (every pixel made a sweep take minutes on CI); both steps meet the
                            // widths saved below.
                            const int step = tabs ? 10 : 5;
                            for (int w = 220; w <= 640; w += step) {
                                window.resizeDocks({dock}, {w}, Qt::Horizontal);
                                for (int k = 0; k < 4; ++k) {
                                    QApplication::processEvents();
                                }
                                // The first line edit (the name): the field column's width.
                                const auto edits = area->widget()->findChildren<QLineEdit*>();
                                const int field = edits.isEmpty() ? -1 : edits.front()->width();
                                // The shown tab's first value field: its own field column.
                                int tabField = -1;
                                if (tabs) {
                                    for (QWidget* f :
                                         tabs->currentWidget()->findChildren<QWidget*>()) {
                                        if (f->isVisible() && (qobject_cast<QAbstractSpinBox*>(f) ||
                                                               qobject_cast<QComboBox*>(f) ||
                                                               qobject_cast<QLineEdit*>(f))) {
                                            tabField = f->width();
                                            break;
                                        }
                                    }
                                }
                                QString problem;
                                // A label whose text needs more lines than its row shows.
                                for (QLabel* l : area->widget()->findChildren<QLabel*>()) {
                                    if (l->isVisible() && l->wordWrap() && !l->text().isEmpty() &&
                                        l->heightForWidth(l->width()) > l->height() + 1) {
                                        problem = QStringLiteral("label '%1' cut off (%2 of %3 px)")
                                                      .arg(l->text().left(30))
                                                      .arg(l->height())
                                                      .arg(l->heightForWidth(l->width()));
                                        break;
                                    }
                                }
                                // The panel, and the shown tab's own page: wider than it shows
                                // only with a scroll bar.
                                QList<QScrollArea*> areas{area};
                                if (tabs) {
                                    if (auto* tab =
                                            qobject_cast<QScrollArea*>(tabs->currentWidget())) {
                                        areas.append(tab);
                                    }
                                }
                                for (QScrollArea* a : areas) {
                                    const int page = a->widget()->width();
                                    const int view = a->viewport()->width();
                                    if (problem.isEmpty() && page > view + 1 &&
                                        !a->horizontalScrollBar()->isVisible()) {
                                        problem = QStringLiteral("page %1 cut off at %2")
                                                      .arg(page)
                                                      .arg(view);
                                    }
                                }
                                if (problem.isEmpty() && lastField >= 0 && field < lastField - 4) {
                                    problem = QStringLiteral("fields squeezed from %1 to %2")
                                                  .arg(lastField)
                                                  .arg(field);
                                }
                                if (problem.isEmpty() && lastTabField >= 0 && tabField >= 0 &&
                                    tabField < lastTabField - 4) {
                                    problem = QStringLiteral("tab fields squeezed from %1 to %2")
                                                  .arg(lastTabField)
                                                  .arg(tabField);
                                }
                                lastField = field;
                                lastTabField = tabField;
                                if (w == 260 || w == 360 || w == 480) { // to look at
                                    dock->grab().save(dir.filePath(
                                        QStringLiteral("at_%1%2.png").arg(name).arg(w)));
                                }
                                if (!problem.isEmpty()) {
                                    std::printf("%swidth %d: %s\n", name.toUtf8().constData(),
                                                dock->width(), problem.toUtf8().constData());
                                    if (problems++ < 6) {
                                        dock->grab().save(
                                            dir.filePath(QStringLiteral("panel_%1%2.png")
                                                             .arg(name)
                                                             .arg(dock->width())));
                                    }
                                }
                            }
                        }
                        std::printf("%d widths with layout problems\n", problems);
                        QApplication::exit(problems == 0 ? 0 : 7);
                        return;
                    }
                    if (parser.isSet(screenshotSim) && parser.isSet(screenshotSimPanel)) {
                        // The panel as it is with the room of a dock on its own: beside the
                        // other docks in the small test window most of it is scrolled away.
                        auto* dock =
                            window.findChild<QDockWidget*>(QStringLiteral("simulationDock"));
                        // With --quiet-windows the floated dock, a window of its own, stays
                        // off the screen and out of the focus as the main window does.
                        const bool quiet = parser.isSet(quietWindows);
                        if (quiet) {
                            dock->setAttribute(Qt::WA_ShowWithoutActivating);
                        }
                        dock->setFloating(true);
                        if (quiet) {
                            dock->move(-20000, -20000);
                        }
                        dock->resize(360, 980);
                        QApplication::processEvents();
                        if (!MainWindowProbe(window).simulationPanel()->grab().save(
                                parser.value(screenshotSimPanel))) {
                            std::fprintf(stderr, "failed to save the simulation panel\n");
                            QApplication::exit(4);
                            return;
                        }
                        dock->setFloating(false);
                    }
                    if (parser.isSet(screenshotWindow) &&
                        !window.grab().save(parser.value(screenshotWindow))) {
                        std::fprintf(stderr, "failed to save window screenshot\n");
                        QApplication::exit(4);
                        return;
                    }
                    if (parser.isSet(screenshotPost)) {
                        // The post dialog is modal: capture it from a timer while it is open.
                        // The progress dialog must be gone by then: hidden, and cancelled so
                        // that nothing shows it again over the program (left live, its timer
                        // would). It may still wait for its deleteLater.
                        auto* capture = new QTimer(&app);
                        QObject::connect(capture, &QTimer::timeout, &app, [&, capture] {
                            // First the post settings: captured if asked, then accepted.
                            if (auto* settings = qobject_cast<ocam::gui::PostProcessDialog*>(
                                    QApplication::activeModalWidget())) {
                                if (parser.isSet(screenshotPostSettings) &&
                                    !settings->grab().save(parser.value(screenshotPostSettings))) {
                                    std::fprintf(stderr, "failed to save the post settings\n");
                                }
                                settings->accept();
                                return;
                            }
                            auto* dialog = qobject_cast<ocam::gui::PostDialog*>(
                                QApplication::activeModalWidget());
                            if (!dialog) {
                                return;
                            }
                            capture->stop();
                            const auto tops = QApplication::topLevelWidgets();
                            const bool progressLeft =
                                std::any_of(tops.begin(), tops.end(), [](const QWidget* w) {
                                    const auto* p = qobject_cast<const QProgressDialog*>(w);
                                    return p && (p->isVisible() || !p->wasCanceled());
                                });
                            if (progressLeft) {
                                std::fprintf(stderr, "the progress dialog is still there\n");
                            }
                            const bool saved = dialog->grab().save(parser.value(screenshotPost));
                            dialog->close();
                            QApplication::exit(progressLeft ? 5 : saved ? 0 : 4);
                        });
                        capture->start(200);
                        window.postProcessSetup();
                        return;
                    }
                    QApplication::exit(0);
                });
            });
            poll->start(100);
        });
    }
    if (!files.isEmpty()) {
        window.openFile(files.front());
    } else if (!parser.isSet(smokeTest) && ocam::gui::StartHub::showAtStartup()) {
        QTimer::singleShot(0, &window, [&window] { window.showStartHub(); });
    }
    return QApplication::exec();
}
