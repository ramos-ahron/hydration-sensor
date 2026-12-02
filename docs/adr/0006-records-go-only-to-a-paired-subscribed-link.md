# Records go only to a paired link that subscribed on this connection

The device sends a **Record** only on an encrypted link whose central wrote the record CCC with notify on during this connection.
The CCC attribute needs an encrypted link for a write, so a central must pair before it can subscribe.
A stored CCC of a bonded peer does not count.
The stack does not call `ccc_write()` when it restores a stored CCC, but it calls it for each CCC write, also when the value does not change.
Thus `BLE_SUBSCRIBED` comes only from a central that is present now.
`ble_decode.py` pairs first for the same reason, and it does not pair again when the host already has a bond.

Pairing uses LE Secure Connections with Just Works.
`auth_cb` has no display or keyboard callbacks, so the device is NoInputNoOutput, and the stack selects Just Works.
A passkey or display callback in `auth_cb` changes the pairing method.
A new peer can pair only in the PAIRING window.
A central can connect at the instant that the window closes, so `connected()` checks the bond again and disconnects a peer that has no bond.

The module follows the stack's rules for advertising and connection objects:

- The stack stops connectable advertising when a central connects, so `connected()` sets `adv_mode` to `ADV_OFF` and calls no stop function.
- A connectable advertising start fails with `-ENOMEM` until the stack frees the connection object of the old link. `adv_start()` then logs that it waits, and `recycled()` starts the advertising again when the object is free.
- `ble_send()` does not take a reference on the connection. The stack keeps connection objects in a static pool, so the pointer stays valid memory. If the link drops during the send loop, `bt_gatt_notify_cb()` returns `-ENOTCONN`. While `adv_mode` is `ADV_OFF`, `recycled()` starts no advertising, so no new link can use the object. A stale `CONNECTION_COMPLETE` in `fsm_msgq` can enter CONNECTED with another `adv_mode` and break this condition (issue #34). Then a new peer can take the connection object and get the remaining fragments of the **Record**. This is not a use after free, because the pool is static.
- On the system work queue the stack does not wait for a free TX buffer, and `ble_send()` returns `-ENOMEM`. On other threads the stack waits. The FSM thread calls `ble_send()`. After `-ENOMEM`, the caller calls again with the same `frag` (ADR 0011).
- `FRAG_MAX` is the largest notification payload: the largest ATT MTU (`CONFIG_BT_L2CAP_TX_MTU`) minus the 3-byte notification header. `RECORD_ATTR` is the characteristic declaration, and `bt_gatt_notify_cb()` sends on its value handle.
- `bt_security_err_to_str()` returns an empty string without `CONFIG_BT_SECURITY_ERR_TO_STR`, so the pairing failure log also prints the error code.

The record store owns the `hs` settings subtree, so `ble_init()` loads only the `bt` subtree of the stack, which holds the bonds and the CCC state (ADR 0007).

Revisit this decision if the device gets a display or a button sequence for a passkey, or if a central must receive **Records** without pairing.
