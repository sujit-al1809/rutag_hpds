from .state import DryerState


def simulate_live_values(state: DryerState) -> None:
    if not state.is_chamber_active:
        state.heater_status = False
        state.dehumid_status = False
        return

    if state.current_temp < state.target_temp:
        state.current_temp = min(state.current_temp + 0.2, state.target_temp + 0.5)
        state.heater_status = state.current_temp < state.target_temp
    else:
        state.current_temp = max(state.current_temp - 0.1, state.target_temp)
        state.heater_status = False

    if state.current_rh > state.target_rh:
        state.current_rh = max(state.current_rh - 0.3, state.target_rh)
        state.dehumid_status = True
    else:
        state.dehumid_status = False

    if state.current_weight > state.stop_weight:
        state.current_weight = max(state.current_weight - 0.4, state.stop_weight)
