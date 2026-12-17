# Logging, countries, and radio profiles

Use the **Station** menu for **Log QSO**, **Logbook**, **Radio profiles**, and **Countries / Club Log**. The profile selector is next to the shDigital title. Profiles never automatically connect or authorize transmission.

## QSO logbook

Completed on-air exchanges save automatically after the final transmitted 73. The QSO status adds “logged” when the save succeeds. **Logbook → Automatically log completed QSOs** controls this behavior. Bench calibration, dry-run previews, halted exchanges, and incomplete QSOs do not automatically create contacts.

A draft captures the contact/station callsigns and grids, actual transmit start, finish, dial and audio frequencies, transmitted RF frequency, FT8/FT4 mode, sent/received reports, transmit power, signoff, and profile ID. Country and DXCC are resolved for the contact's UTC date when saving. **Log QSO** opens an editable form for the current/last draft; **Logbook → New QSO** creates a manual record. Existing records can be edited or deleted with confirmation.

The local SQLite database is `logbook.sqlite` under Qt's per-user `AppLocalDataLocation`. A unique exchange key makes completion/save retries update the same record. The on-screen logbook shows the newest 1,000 records and supports filtering; ADIF export includes the entire database. FT4 exports as `MODE=MFSK`, `SUBMODE=FT4`; FT8 exports as `MODE=FT8`. Start/end dates are UTC, including contacts that cross midnight. Contacts stay on this computer unless you set up [QRZ Logbook](#qrz-logbook) upload or UDP logging.

### ADIF import

**Logbook → Import ADIF…** adds the contacts in an `.adi` file from another logger, LoTW or Club Log, so the worked, new DXCC and new grid cues and Auto Reply know about them. Halt transmitting first.

- A contact already logged with the same call, band and mode within 10 minutes is left alone, so a file can be imported again.
- Records without a usable callsign, date and time, band or mode are skipped and counted.
- All modes are kept. Cues compare by band and mode, so an SSB contact does not count as worked on FT8.
- The file's DXCC entity is used when it has one; otherwise the country data decides by call and date.
- Imported contacts are not looked up on QRZ or sent by UDP. ADIF fields shDigital does not use, such as QSL status, are not kept.

### QRZ Logbook

**Station ▾ → QRZ Logbook…** (also **QRZ…** in the logbook) sends contacts to your logbook on QRZ.com and downloads it. Enter the logbook's API key from its settings on QRZ.com; this is not your QRZ password. QRZ requires a subscription for this. The key is stored in the system keychain.

- With **Upload new QSOs automatically**, each newly logged contact is sent, after its QRZ XML lookup if that is on. Contacts logged while offline wait and are sent later, also after a restart.
- Imported and earlier contacts are sent only by **Upload whole log…**. Contacts QRZ already has are never overwritten, so confirmations there are safe.
- A contact QRZ does not accept is listed with QRZ's reason. Edit it, or use **Retry uploads**. Each QRZ logbook takes one callsign, so contacts made as a portable call need their own logbook.
- Editing or deleting a contact after it was uploaded does not change it on QRZ.
- **Download QRZ log…** saves the whole QRZ logbook as an ADIF file, exactly as QRZ sends it with every field, for QLog or another logger. A download that fails or is incomplete saves nothing.

### Backups

The app copies the logbook to `backups/` beside `logbook.sqlite` at the first start of each UTC day (the last 10 are kept) and before each import (the last 5). An empty log is never backed up, and an import stops if its backup fails. **Station ▾ → Show log files** opens the folder that holds both on a desktop computer.

To restore, quit shDigital, replace `logbook.sqlite` with a backup of your choice, and start again. The iPad app makes the same backups but has no way to restore them yet.

## Stations that heard you

**Settings → Mark stations that heard me (PSK Reporter)** puts a dot on the decode line of each station that reported receiving you on that band in the last 30 minutes:

| Dot | Your signal there |
| --- | --- |
| Green | 0 dB or better |
| Yellow | -10 to -1 dB |
| Orange | below -10 dB |
| Grey | heard, no strength given |

Hover over the line for the exact report and its age. After you transmit, the app looks up your callsign on [PSK Reporter](https://pskreporter.info) at most every five minutes, so dots appear a few minutes late. A numbered receiver such as `K1ABC-2` counts as `K1ABC`; the newest report is shown. Many stations do not send reports: no dot does not mean you were not heard. The dots never affect Auto Reply.

## Country data

The supplied Club Log application key is internal and is not user-configurable. The app requests `https://cdn.clublog.org/cty.php` with the key, extracts gzip responses, validates Club Log XML, and atomically replaces its local `cty.xml` cache. Startup requests an update when the cache is missing or more than seven days old. A failed download or invalid update retains existing data. XML/gzip files can also be imported manually.

Lookups prefer dated exact callsign exceptions, reject dated invalid operations, then use the longest matching prefix. Portable operating prefixes such as `EA8/AA5SH` and `W1AW/EA8` take priority over the home call; `/P` and `/QRP` are suffixes. `/MM` and `/AM` have no assumed land DXCC. Country names appear in both receive lists, in the selected contact/Transmit area, and in the QSO form/logbook.

The existing Xojo reference in this repository uses cty.csv rather than the newer Club Log API. Its bundled Contest Country Files #3617 provide offline fallback data before the first successful Club Log update. The original license is preserved in `src/app/data/country-files-copyright.txt` and included in app resources. Club Log data is downloaded to the user's cache rather than bundled in the repository.

## Radio profiles and layout

Each profile has a stable ID and schema version, name, radio type, connection method, host/port, saved password, and fields for future username/serial/audio transports. The current transport supports **Elecraft K4 + Network**; other profiles can be stored but cannot connect yet.

Connection credentials save to that profile when Connect RX is pressed and are restored when the profile is selected. Radio credentials are local settings data, not embedded application defaults. Profiles can be created, edited, or deleted while disconnected; one profile is always retained. Existing single-radio host/port settings migrate to the initial K4 profile.

Window position, size, maximized state, receiver divider position, Sub RX visibility, and independent Main/Sub decode modes save per profile when closing or switching profiles. Drag the divider between the receivers to change their proportions. Off-screen geometry is constrained to the available screen when restored. Decode highlight and station identity settings remain shared.

TX audio level and ALC calibration save per profile. Switching profiles reloads that radio's calibration. Changing a profile's host, port, radio type, connection method, or audio devices invalidates its saved calibration. Existing single-radio calibration migrates into the initial profile. Profiles and layout changes never bypass the existing transmit guards.

## Build and validation

The desktop app now requires Qt Sql (including its SQLite driver), Qt Quick Dialogs at runtime, and zlib in addition to the existing Qt dependencies. macOS SDKs provide zlib; Linux development builds typically need `zlib1g-dev` and the Qt SQLite driver package.

The station service tests cover XML exceptions/invalid operations, portable prefixes, date boundaries, gzip errors, profile persistence, SQLite reopen/deduplication/editing, and ADIF mode/date fields. App tests cover automatic completion logging and per-profile password/layout restoration, and open all new dialogs during the GUI smoke test. Set `SHDIGI_CTY_TEST_XML` to a downloaded XML file for a real-data lookup test; set `SHDIGI_CTY_TEST_DOWNLOAD=1` to opt into the live Club Log download/cache test.
