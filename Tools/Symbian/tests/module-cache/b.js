export { alias as fromA, default as dflt } from "./a.js";
import * as nested from "./c.js";
export { nested };
export * from "./c.js";
export var own = "own of b";
export default 42;
