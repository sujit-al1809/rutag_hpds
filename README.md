# HPDS UI Flask Backend

This workspace contains a Flask version of the drying chamber dashboard extracted from the ESP32 sketch.

## Run

1. Create and activate a Python virtual environment.
2. Install dependencies:

```bash
pip install -r requirements.txt
```

3. Set the Turso connection variables before starting the app:

```powershell
$env:TURSO_DATABASE_URL = "libsql://dryer-db-suijt-01.aws-ap-south-1.turso.io"
$env:TURSO_AUTH_TOKEN = "your_turso_token_here"
```

4. Start the app:

```bash
python app.py
```

Open `http://127.0.0.1:5000/` in your browser.

## Notes

- `/api/data` returns the live JSON payload used by the dashboard.
- `/startstop` toggles the chamber state.
- `/save` updates the control parameters.
- The Flask backend now persists the dryer state to Turso through `libsql-client`.
- If the Turso environment variables are missing, the app falls back to in-memory-only mode.
- The dashboard no longer uses mock simulation data; it only reflects real ESP32 telemetry and stored state.

## ESP32 Connection

Use the Flask app as the shared backend between the ESP32 firmware and the dashboard:

1. Point the ESP32 to the same Wi-Fi network as the Flask server.
2. Set the Flask server URL in the firmware, for example `http://192.168.1.50:5000`.
3. On boot or periodically, `GET /api/device/config` to fetch the latest setpoints.
4. After reading sensors, `POST /api/device/telemetry` with `current_weight`, `current_temp`, `current_rh`, `heater_status`, `dehumid_status`, and `is_chamber_active`.
5. Keep Turso credentials only on the Flask server. Do not place the Turso auth token in the ESP32 firmware.

The dashboard will keep reading `/api/data`, which now reflects the same shared state.

For a live mobile check, open `/api/device/state`. The config endpoint also includes live `current_temp` and `current_rh` fields now, so the phone can show both settings and real readings.

## Layout

- `app.py` is the Flask entrypoint.
- `dryer_dashboard/state.py` holds the dryer state model and target calculations.
- `dryer_dashboard/turso.py` manages Turso connection, load, and save operations.
- `dryer_dashboard/routes.py` registers the dashboard routes.
- `dryer_dashboard/logic.py` contains the live state simulation.
- `esp32_code.ino` is the ESP32 sketch that connects to Flask and pushes telemetry.