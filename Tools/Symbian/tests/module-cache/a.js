let counter = 0;
const value = "aliased";
export { counter, value as alias };
export function increment() { ++counter; }
export default function () { return "default of a"; }
export let late;
await null;
late = "after await";
