from flask import Flask, jsonify, redirect, render_template, request, url_for

from .state import DryerState, compute_targets
from .turso import TursoStore


def register_routes(app: Flask, state: DryerState, store: TursoStore) -> None:
    @app.route("/")
    def index() -> str:
        compute_targets(state)
        store.save_state(state)
        return render_template("index.html", state=state)

    @app.route("/api/data")
    def api_data():
        compute_targets(state)
        store.save_state(state)
        payload = {
            "st": state.is_chamber_active,
            "w": round(state.current_weight, 1),
            "t": round(state.current_temp, 1),
            "tt": int(round(state.target_temp)),
            "h": round(state.current_rh, 1),
            "th": int(round(state.target_rh)),
            "m": "MANUAL" if state.is_manual_mode else "AUTO",
            "heater": state.heater_status,
            "dehumid": state.dehumid_status,
        }
        return jsonify(payload)

    @app.get("/api/device/config")
    def device_config():
        compute_targets(state)
        return jsonify(store.config_payload(state))

    @app.get("/api/device/state")
    def device_state():
        compute_targets(state)
        store.save_state(state)
        return jsonify({
            "current_temp": state.current_temp,
            "current_rh": state.current_rh,
            "current_weight": state.current_weight,
            "target_temp": state.target_temp,
            "target_rh": state.target_rh,
            "is_active": state.is_chamber_active,
            "heater": state.heater_status,
            "dehumid": state.dehumid_status,
            "mode": "MANUAL" if state.is_manual_mode else "AUTO",
        })

    @app.post("/api/device/telemetry")
    def device_telemetry():
        data = request.get_json(silent=True) or request.form

        state.current_weight = float(data.get("current_weight", state.current_weight))
        state.current_temp = float(data.get("current_temp", state.current_temp))
        state.current_rh = float(data.get("current_rh", state.current_rh))
        state.heater_status = str(data.get("heater_status", state.heater_status)).lower() in {"1", "true", "yes", "on"}
        state.dehumid_status = str(data.get("dehumid_status", state.dehumid_status)).lower() in {"1", "true", "yes", "on"}
        state.is_chamber_active = str(data.get("is_chamber_active", state.is_chamber_active)).lower() in {"1", "true", "yes", "on"}

        compute_targets(state)
        store.update_live_snapshot(
            current_weight=state.current_weight,
            current_temp=state.current_temp,
            current_rh=state.current_rh,
            heater_status=state.heater_status,
            dehumid_status=state.dehumid_status,
            is_chamber_active=state.is_chamber_active,
        )
        return jsonify({"ok": True})

    @app.post("/api/device/clear-live")
    def clear_live_state():
        state.current_weight = 0.0
        state.current_temp = 0.0
        state.current_rh = 0.0
        state.heater_status = False
        state.dehumid_status = False
        store.save_state(state)
        return jsonify({"ok": True, "message": "Live values reset"})

    @app.post("/startstop")
    def start_stop():
        state.is_chamber_active = not state.is_chamber_active
        if state.is_chamber_active:
            state.current_weight = max(state.current_weight, 750.0)
        store.save_state(state)
        return redirect(url_for("index"))

    @app.post("/save")
    def save():
        state.is_manual_mode = request.form.get("op_mode", "0") == "1"
        state.max_temp_limit = float(request.form.get("max_t", state.max_temp_limit))
        state.stop_weight = float(request.form.get("stop_w", state.stop_weight))
        state.initial_temp = float(request.form.get("init_t", state.initial_temp))
        state.weight_step_pct = float(request.form.get("w_step_pct", state.weight_step_pct))
        state.temp_step = float(request.form.get("t_step", state.temp_step))
        state.initial_rh = float(request.form.get("init_rh", state.initial_rh))
        state.rh_step = float(request.form.get("rh_step", state.rh_step))
        state.manual_target_temp = min(float(request.form.get("man_t", state.manual_target_temp)), state.max_temp_limit)
        state.manual_target_rh = float(request.form.get("man_rh", state.manual_target_rh))

        compute_targets(state)
        store.save_state(state)
        return redirect(url_for("index"))