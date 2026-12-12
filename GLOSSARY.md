# Hydration sensor

A wearable that measures hydration, keeps each result on the device, and delivers the results to a bonded laptop over BLE.

## Language

### Results and delivery

**Record**:
One stored measurement result or reject, kept in the **Log** with an ID, until the **Uplink** delivers it or the **Log** overwrites it.
_Avoid_: entry, sample, packet (a packet is the wire form of a **Record**)

**Reject**:
A **Record** whose measurement the device refused.
It holds a **Reject reason**.
A motion or math **Reject** keeps its measured values; a charging or AFE **Reject** holds none.
_Avoid_: error record, failed measurement

**Reject reason**:
Why the device refused a measurement: charging, AFE fault, math failure, or motion during the sweep.
The value "none" means the **Record** is not a **Reject**.
_Avoid_: error code, fault code

**Log**:
The fixed-size ring of **Records** in the device's flash, which overwrites the oldest **Record** when it is full.
_Avoid_: store, ring buffer, history

**Uplink**:
The delivery of unsent **Records** from the **Log** to the connected laptop, one **Record** at a time, oldest first.
_Avoid_: sync, upload, transmit

**Unsendable record**:
A **Record** the **Uplink** can never deliver because it cannot be read or parsed.
A transient read error does not make a **Record** unsendable.
_Avoid_: bad record, poison record, corrupt record

### Diagnostics

**Crash report**:
What the device saved about an unplanned reset: the reset reason and, for a fatal error, the CPU state, a stack snapshot and the last log lines.
The device keeps the first one until it is cleared, and counts the crashes after it.
A Crash report is not a **Record**, and the **Uplink** does not send it.
_Avoid_: dump, coredump, crash log, fault log

**Failure report**:
What the device saved when it entered ERROR or FAULT: the event, the init step and error code where known, and the last log lines.
The device keeps only the latest one.
_Avoid_: error report, error log, fault report
