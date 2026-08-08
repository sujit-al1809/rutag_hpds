import os
from typing import Any

from .state import DryerState

try:
    from libsql_client import create_client_sync
except ImportError:  # pragma: no cover - dependency is optional during import checks
    create_client_sync = None


CREATE_TABLE_SQL = """
CREATE TABLE IF NOT EXISTS dryer_state (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    is_manual_mode INTEGER NOT NULL,
    initial_temp REAL NOT NULL,
    temp_step REAL NOT NULL,
    max_temp_limit REAL NOT NULL,
    initial_rh REAL NOT NULL,
    rh_step REAL NOT NULL,
    weight_step_pct REAL NOT NULL,
    stop_weight REAL NOT NULL,
    manual_target_temp REAL NOT NULL,
    manual_target_rh REAL NOT NULL,
    target_temp REAL NOT NULL,
    target_rh REAL NOT NULL,
    current_weight REAL NOT NULL,
    current_temp REAL NOT NULL,
    current_rh REAL NOT NULL,
    is_chamber_active INTEGER NOT NULL,
    heater_status INTEGER NOT NULL,
    dehumid_status INTEGER NOT NULL
)
""".strip()


class TursoStore:
    def __init__(self, database_url: str | None, auth_token: str | None) -> None:
        self.database_url = database_url
        self.auth_token = auth_token
        self.client = None

    @classmethod
    def from_env(cls) -> "TursoStore":
        return cls(
            os.environ.get("TURSO_DATABASE_URL", "libsql://dryer-db-suijt-01.aws-ap-south-1.turso.io"),
            os.environ.get("TURSO_AUTH_TOKEN"),
        )

    @property
    def enabled(self) -> bool:
        return bool(self.database_url and self.auth_token and create_client_sync)

    def initialize(self) -> None:
        if not self.enabled:
            return

        try:
            self.client = create_client_sync(self.database_url, auth_token=self.auth_token)
            self.client.execute(CREATE_TABLE_SQL)
        except Exception as exc:  # pragma: no cover - defensive fallback for local runs
            self.client = None
            print(f"Turso database disabled: {exc}")

    def load_state(self, state: DryerState) -> None:
        if not self.client:
            return

        try:
            result = self.client.execute("SELECT * FROM dryer_state WHERE id = 1")
            if not result.rows:
                return

            row = dict(zip(result.columns, result.rows[0]))
            loaded_state = DryerState.from_row(row)
            for field_name, value in loaded_state.__dict__.items():
                setattr(state, field_name, value)
        except Exception as exc:  # pragma: no cover - defensive fallback for local runs
            print(f"Unable to load Turso state: {exc}")

    def save_state(self, state: DryerState) -> None:
        if not self.client:
            return

        try:
            self.client.execute(
                """
                INSERT INTO dryer_state (
                    id,
                    is_manual_mode,
                    initial_temp,
                    temp_step,
                    max_temp_limit,
                    initial_rh,
                    rh_step,
                    weight_step_pct,
                    stop_weight,
                    manual_target_temp,
                    manual_target_rh,
                    target_temp,
                    target_rh,
                    current_weight,
                    current_temp,
                    current_rh,
                    is_chamber_active,
                    heater_status,
                    dehumid_status
                ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                ON CONFLICT(id) DO UPDATE SET
                    is_manual_mode = excluded.is_manual_mode,
                    initial_temp = excluded.initial_temp,
                    temp_step = excluded.temp_step,
                    max_temp_limit = excluded.max_temp_limit,
                    initial_rh = excluded.initial_rh,
                    rh_step = excluded.rh_step,
                    weight_step_pct = excluded.weight_step_pct,
                    stop_weight = excluded.stop_weight,
                    manual_target_temp = excluded.manual_target_temp,
                    manual_target_rh = excluded.manual_target_rh,
                    target_temp = excluded.target_temp,
                    target_rh = excluded.target_rh,
                    current_weight = excluded.current_weight,
                    current_temp = excluded.current_temp,
                    current_rh = excluded.current_rh,
                    is_chamber_active = excluded.is_chamber_active,
                    heater_status = excluded.heater_status,
                    dehumid_status = excluded.dehumid_status
                """,
                state.to_db_params(),
            )
        except Exception as exc:  # pragma: no cover - defensive fallback for local runs
            print(f"Unable to save Turso state: {exc}")

    def update_live_snapshot(
        self,
        *,
        current_weight: float,
        current_temp: float,
        current_rh: float,
        heater_status: bool,
        dehumid_status: bool,
        is_chamber_active: bool,
    ) -> None:
        if not self.client:
            return

        try:
            self.client.execute(
                """
                UPDATE dryer_state
                SET
                    current_weight = ?,
                    current_temp = ?,
                    current_rh = ?,
                    heater_status = ?,
                    dehumid_status = ?,
                    is_chamber_active = ?
                WHERE id = 1
                """,
                (
                    current_weight,
                    current_temp,
                    current_rh,
                    int(heater_status),
                    int(dehumid_status),
                    int(is_chamber_active),
                ),
            )
        except Exception as exc:  # pragma: no cover - defensive fallback for local runs
            print(f"Unable to update Turso telemetry: {exc}")

    def config_payload(self, state: DryerState) -> dict[str, Any]:
        return {
            "op_mode": 1 if state.is_manual_mode else 0,
            "max_t": state.max_temp_limit,
            "stop_w": state.stop_weight,
            "init_t": state.initial_temp,
            "w_step_pct": state.weight_step_pct,
            "t_step": state.temp_step,
            "init_rh": state.initial_rh,
            "rh_step": state.rh_step,
            "man_t": state.manual_target_temp,
            "man_rh": state.manual_target_rh,
            "is_active": state.is_chamber_active,
            "target_temp": state.target_temp,
            "target_rh": state.target_rh,
            "current_temp": state.current_temp,
            "current_rh": state.current_rh,
            "current_weight": state.current_weight,
            "heater": state.heater_status,
            "dehumid": state.dehumid_status,
        }
