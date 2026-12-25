# Working rules

- Never guess. Addresses, struct offsets, Apple behaviour and RAM figures come from `rvx-sdk/osos-2.0.5.h`, Ghidra, the emulator or hardware. If you cannot find it, say so.
- Payload, patching, SDK, tools and host code name every Apple function, data address, hook site, struct offset, vtable slot, resource id, register and constant through `rvx-sdk/osos-2.0.5.h`. Never write one as a number.
- A missing name goes to [RepriseOS/reversing](https://github.com/RepriseOS/reversing) first, as its `docs/symbols.md` describes. It reaches `rvx-sdk/` with the PR of the Refresh firmware symbols workflow. Never edit `rvx-sdk/osos-2.0.5.h`, `osos-2.0.5.ld` or `names.py` by hand.
- A local struct that mirrors an Apple one asserts each field against its header name. Expected and replacement instruction words in site tables and patches stay numeric.
- `python3 rvx-sdk/names.py --header rvx-sdk/osos-2.0.5.h --allow names.allow payload patching rvx-sdk tools host loader usb-helper` lists values written as numbers. CI runs it. `names.allow` lists test fixtures, generated ids, the BootROM and DFU host code, and values the header has no name for. Addresses of Apple's NOR loader and the BootROM go in `loader/apple/layout.h` and `usb-helper/memory.h`.
- Third-party extensions may use raw addresses and raw sites. `rvx-sdk/docs/firmware-symbols.md` asks them to add names to reversing.
- Verify in the emulator before saying a change works. Use `ipodvm` from the emulator repository. Quit only VMs you launched.
- Report measurements, progress and open problems in the conversation. Never in committed files.
- Never commit Apple firmware bytes, decrypted images or disk images.
- Keep the change to what was asked. Put unrelated findings in the conversation.
- Commit and push only when asked. No generated-by trailers in commit messages.
