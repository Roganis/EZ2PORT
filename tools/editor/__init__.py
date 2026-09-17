"""The theme editor's pages beyond the clip editor (EDITOR-ROADMAP.md).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

tools/clipedit.py is the server; each module here adds routes through
`handle(h, state, method, url)` (True when it answered) and keeps its page
as a string constant, the way clipedit keeps PAGE and PICKER. Nothing here
writes into the game tree: every write goes to the theme folder.
"""
