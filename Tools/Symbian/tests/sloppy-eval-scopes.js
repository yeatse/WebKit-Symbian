// Variables of outer functions after a sloppy eval, which can add variables
// to any scope in between. Run with jsc, or load it in the browser.
(function () {
    const report = globalThis.print || (text => document.title = text);
    let checks = 0;
    function same(actual, expected, what) {
        ++checks;
        if (actual !== expected)
            throw new Error(`${what}: ${actual} instead of ${expected}`);
    }
    // The same code, first in the interpreter and then compiled.
    const rounds = 3000;

    function outer() {
        var x = "outer", untouched = 7, count = 0;
        function middle(code, y) {
            eval(code);
            return {
                read() { return x; },
                write(value) { x = value; },
                remove(name) { return eval("delete " + name); },
                add(more) { eval(more); return x; },
                deep() { { let a = y; { let b = a; return (() => () => untouched + b + count)()(); } } },
                increment() { ++count; },
                kind() { return typeof x; },
            };
        }
        return { middle, x: () => x };
    }

    const { middle, x } = outer();
    const plain = middle("", 1), injected = middle("var x = 'injected';", 2), late = middle("", 3), withOther = middle("var z = 1;", 4);
    for (let i = 0; i < rounds; ++i) {
        same(plain.read(), "outer", "plain read");
        same(injected.read(), "injected", "injected read");
        same(withOther.read(), "outer", "read past another variable");
        plain.increment();
        same(plain.deep(), 7 + 1 + i + 1, "deep read");
        same(injected.deep(), 7 + 2 + i + 1, "deep read past an injected variable");
        same(late.add(""), "outer", "eval without a variable");
        same(injected.kind(), "string", "typeof");
    }

    same(late.add("var x = 'local';"), "local", "variable of the eval's own function");
    same(late.read(), "outer", "its neighbour");
    injected.write("changed");
    same(injected.read(), "changed", "write to an injected variable");
    same(x(), "outer", "which leaves the outer one");
    same(injected.remove("x"), true, "delete");
    for (let i = 0; i < rounds; ++i)
        same(injected.read(), "outer", "read after delete");
    injected.write("both");
    same(plain.read(), "both", "write to the outer variable");

    // The scope that declares the variable gets others.
    function declaring(code) {
        var own = 1;
        const read = () => own, add = more => eval(more);
        eval(code);
        return { read, set(value) { own = value; }, add };
    }
    const scopes = [declaring(""), declaring("var extra = 5;"), declaring("var own = 9;")];
    for (let i = 0; i < rounds; ++i) {
        same(scopes[0].read(), i ? i - 1 : 1, "declaring scope");
        same(scopes[1].read(), 1, "declaring scope with another variable");
        same(scopes[2].read(), 9, "declared again");
        scopes[0].set(i);
    }

    // A with statement in between.
    const object = { };
    const inWith = Function("object", "var v = 'function'; with (object) { return () => v; }")(object);
    for (let i = 0; i < rounds; ++i) {
        if (i == rounds / 2)
            object.v = "object";
        same(inWith(), i < rounds / 2 ? "function" : "object", "with");
    }

    // One function in many scopes, so that only the scope tells them apart.
    for (let i = 0; i < rounds; ++i) {
        const name = i % 3 ? "x" : "other";
        same(middle(`var ${name} = ${i};`, 0).read(), i % 3 ? i : "both", "fresh scope");
    }
    report(`PASS ${checks} checks`);
})();
