from flask import Flask

from dryer_dashboard.routes import register_routes
from dryer_dashboard.state import DryerState, compute_targets
from dryer_dashboard.turso import TursoStore


def create_app() -> Flask:
    app = Flask(__name__, template_folder="templates")
    state = DryerState()
    store = TursoStore.from_env()

    store.initialize()
    store.load_state(state)
    compute_targets(state)
    store.save_state(state)

    register_routes(app, state, store)
    return app


app = create_app()


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000, debug=False)