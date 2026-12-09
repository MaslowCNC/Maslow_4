import { render } from "preact";
import { App } from "./app.jsx";
import "./styles.css";

// iOS Safari only applies :active (the buttons' pressed look) once the page listens for touches
document.addEventListener("touchstart", () => {}, { passive: true });

render(<App />, document.getElementById("app"));
