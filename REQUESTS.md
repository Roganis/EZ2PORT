# Requests from the port session to the decomp session

The port must not edit `src/` or `include/` (see `OWNERSHIP.md`). When it needs
a change there, append an entry here and the decomp session makes it and
re-verifies with reccmp.

## Format

    ### <what is needed>
    - **why**: what breaks without it
    - **evidence**: an address whose disassembly proves the change is right
    - **status**: open / done (commit)

Evidence is not optional. "The port would be tidier" is not a reason to touch a
verified layout; "function 0x4xxxxx reads +0x18 as a float, so the `int` there
is wrong" is.

---

*(no requests yet)*
