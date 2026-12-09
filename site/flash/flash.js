// Entry point of the web flasher (site/flash.html): app.js with esptool-js
// (vendored, no third-party CDN) and the browser's Web Serial.
import { ESPLoader, Transport } from "../vendor/esptool-js-0.7.1.js";
import { init } from "./app.js";

init({ ESPLoader, Transport, serial: navigator.serial });
