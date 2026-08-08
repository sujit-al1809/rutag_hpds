from dataclasses import dataclass
from typing import Any


@dataclass
class DryerState:
    is_manual_mode: bool = False
    initial_temp: float = 36.0
    temp_step: float = 2.0
    max_temp_limit: float = 65.0
    initial_rh: float = 40.0
    rh_step: float = 2.0
    weight_step_pct: float = 5.0
    stop_weight: float = 470.0
    manual_target_temp: float = 36.0
    manual_target_rh: float = 40.0
    target_temp: float = 36.0
    target_rh: float = 40.0
    current_weight: float = 0.0
    current_temp: float = 0.0
    current_rh: float = 0.0
    is_chamber_active: bool = False
    heater_status: bool = False
    dehumid_status: bool = False

    def to_db_params(self) -> tuple[Any, ...]:
        return (
            1,
            int(self.is_manual_mode),
            self.initial_temp,
            self.temp_step,
            self.max_temp_limit,
            self.initial_rh,
            self.rh_step,
            self.weight_step_pct,
            self.stop_weight,
            self.manual_target_temp,
            self.manual_target_rh,
            self.target_temp,
            self.target_rh,
            self.current_weight,
            self.current_temp,
            self.current_rh,
            int(self.is_chamber_active),
            int(self.heater_status),
            int(self.dehumid_status),
        )

    @classmethod
    def from_row(cls, row: dict[str, Any]) -> "DryerState":
        return cls(
            is_manual_mode=bool(row["is_manual_mode"]),
            initial_temp=float(row["initial_temp"]),
            temp_step=float(row["temp_step"]),
            max_temp_limit=float(row["max_temp_limit"]),
            initial_rh=float(row["initial_rh"]),
            rh_step=float(row["rh_step"]),
            weight_step_pct=float(row["weight_step_pct"]),
            stop_weight=float(row["stop_weight"]),
            manual_target_temp=float(row["manual_target_temp"]),
            manual_target_rh=float(row["manual_target_rh"]),
            target_temp=float(row["target_temp"]),
            target_rh=float(row["target_rh"]),
            current_weight=float(row["current_weight"]),
            current_temp=float(row["current_temp"]),
            current_rh=float(row["current_rh"]),
            is_chamber_active=bool(row["is_chamber_active"]),
            heater_status=bool(row["heater_status"]),
            dehumid_status=bool(row["dehumid_status"]),
        )


def clamp(value: float, minimum: float, maximum: float) -> float:
    return max(minimum, min(maximum, value))


def compute_targets(state: DryerState) -> None:
    if state.is_manual_mode:
        state.target_temp = clamp(state.manual_target_temp, 0.0, state.max_temp_limit)
        state.target_rh = clamp(state.manual_target_rh, 0.0, 100.0)
        return

    state.target_temp = clamp(state.initial_temp, 0.0, state.max_temp_limit)
    state.target_rh = clamp(state.initial_rh, 0.0, 100.0)
