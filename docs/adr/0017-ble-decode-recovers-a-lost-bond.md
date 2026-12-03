# ble_decode.py removes the host bond when the bonds do not match

When the link fails before the subscribe, `ble_decode.py` assumes that the bonds on the host and the device do not match.
There are two cases:

- The device lost its bond, for example after an erase. The host encrypts with its old key, the device has no key to match, and the host never pairs again by itself.
- The host lost its bond. The device refuses pairing outside the PAIRING window.

Both cases recover when the host has no bond and pairs in a new PAIRING window.
So the script removes the host bond and tries again until a new PAIRING window opens or `REPAIR_WAIT_S` is over.
A device with a bond also advertises outside the window, so one attempt can be too early, and the script tries again every `REPAIR_RETRY_S`.

The script also removes the bond after a connect failure that has a different cause (issue #42).

Revisit this decision when issue #42 is fixed.
