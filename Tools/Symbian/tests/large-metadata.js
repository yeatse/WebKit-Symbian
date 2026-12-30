// A function whose metadata is larger than the offset of one ARM instruction.
// Run with jsc, or load it in the browser.
(function () {
    const report = globalThis.print || (text => document.title = text);
    // Comparing the constructor with Array marks metadata at the end of the table,
    // that of the catches is in the middle.
    const catches = "try { if (fail) throw i; } catch (error) { sum += error; }\n".repeat(400);
    const reads = "sum += o.a;\n".repeat(400);
    const test = new Function("o", "i", "fail", "Array", `let sum = 0;\n${catches}${reads}${"sum += new Array(i).length;\n".repeat(200)}return sum;`);
    function Other(length) { this.length = length; }
    let calls = 0;
    for (const constructor of [Array, Other]) {
        for (let i = 0; i < 300; ++i) {
            const fail = !(i % 50);
            const sum = test({ a: 1 }, 2, fail, constructor);
            const expected = 400 + 400 + (fail ? 800 : 0);
            if (sum !== expected)
                throw new Error(`call ${calls}: ${sum} instead of ${expected}`);
            ++calls;
        }
        globalThis.gc?.();
    }
    report(`PASS: large-metadata ${calls}`);
})();
