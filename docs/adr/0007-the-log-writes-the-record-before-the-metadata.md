# The Log writes the Record before the metadata

The **Log** keeps each **Record** in a settings key with its slot number, and it keeps one metadata key.
The keys are under `CONFIG_RECORD_SETTINGS_ROOT` (`hs` in the app):

- `<root>/meta` holds 12 bytes: the next ID, the count, the lost count and the boot counter.
- `<root>/r/<slot>` holds one slot. Byte 0 is the sent flag, byte 1 is the length, and the **Record** bytes follow.

The slot of a **Record** is its ID modulo `SLOTS`.
The ID is 16 bits and wraps at 65536, so the slot sequence stays continuous at the wrap only if `SLOTS` divides 65536.
A `BUILD_ASSERT` stops a build where it does not.
`CONFIG_RECORD_SLOTS` is 4 to 512, so a slot number has 1 to 3 digits, and `SLOT_DIGITS` sizes the key buffer for that range.
A longer key would be cut by `snprintf()`, and two slots would then share one key.

At boot `record_init()` loads the metadata and the 2-byte header of each slot into a RAM mirror.
The **Record** bytes stay in flash.
The boot load does not check the length byte. `rd_slot()` checks it before each copy, and it sets the length to 0 before the load, so a missing key or a failed read makes the read fail.
`settings_load_subtree_direct()` returns 0 for any return value of its callback, so the length byte is the only signal of a failed read.
`settings_name_steq()` sets its `next` argument to NULL on an exact match, and `set_cb()` uses that to accept only the key `meta`.

`record_put()` writes the slot first and the metadata second.
Thus a power cut cannot leave metadata that points to a missing **Record**.
A power cut between the two writes, or a failed metadata write, leaves these results, and we accept them because the window is one NVS write:

- In a full **Log**, the oldest ID now serves the new bytes until the next put succeeds, and the lost count does not change. `record_next_unsent()` goes by the mirror, which keeps the sent flag of the replaced **Record** until a reboot. The next put that succeeds writes the slot again and counts a lost **Record** if that flag is 0.
- In a **Log** that is not full, no ID serves the new bytes, and the next put overwrites them.
- The next ID does not change, so the next put gets the same ID. The packet sequence is `record_next_id()`, so a **Record** reported as `-EIO` can still reach the laptop, and the laptop then sees two different **Records** with the same sequence. After a failed metadata write they also have the same session. After a power cut, `record_init()` gives the next **Record** a new session. Nothing on the laptop removes duplicates by ID.

We rejected a rollback on `-EIO`, because it does not cover a power cut, and the rollback write can fail for the same reason as the metadata write (issue #20).
Only one thread may call `record_put()`, and the caller puts `record_next_id()` into the **Record** before it stores it.

Revisit this decision when the **Record** format changes next, because slots that describe themselves would remove the duplicate sequence.
