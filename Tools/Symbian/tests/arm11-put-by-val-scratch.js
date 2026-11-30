// Keyed stores whose 32-bit inline caches run short of scratch registers: keyed
// array length stores. Out-of-line transitions and private field definitions
// cover the neighbouring cases that share the register assignment.
(function () {
    'use strict';
    function check(condition, message) {
        if (!condition) throw new Error(message);
    }

    const lengthKey = 'len' + 'gth';
    function setLength(array, length) { array[lengthKey] = length; }
    function putKeyed(object, key, value) { object[key] = value; }

    class Base { constructor(object) { return object; } }
    class Stamp extends Base {
        #a = 1; #b = 2; #c = 3; #d = 4; #e = 5; #f = 6; #g = 7; #h = 8;
        static sum(object) { return object.#a + object.#b + object.#c + object.#d + object.#e + object.#f + object.#g + object.#h; }
        static bump(object, value) { object.#h = value; }
    }

    const keys = ['p0', 'p1', 'p2', 'p3', 'p4', 'p5', 'p6', 'p7'];
    let total = 0;
    for (let i = 0; i < 6000; ++i) {
        const shape = i % 3;
        const array = shape === 0 ? [1, 2, 3, 4] : shape === 1 ? [1.5, 2.5, 3.5, 4.5] : [{}, 'x', null, 4];
        setLength(array, 2);
        check(array.length === 2 && array[2] === undefined && !(2 in array), 'array length shrink');
        setLength(array, 5);
        check(array.length === 5 && !(3 in array) && array[4] === undefined, 'array length growth');
        total += array.length;

        const object = {a: 1, b: 2, c: 3, d: 4, e: 5, f: 6};
        for (let k = 0; k < keys.length; ++k)
            putKeyed(object, keys[k], i + k);
        check(object.f === 6 && object.p0 === i && object.p7 === i + 7, 'keyed out-of-line transition');
        total += object.p7 - i;

        const stamped = new Stamp({a: 1, b: 2, c: 3, d: 4, e: 5, f: 6});
        Stamp.bump(stamped, i);
        check(stamped.f === 6 && Stamp.sum(stamped) === 28 + i, 'private field out-of-line transition');
        total += Stamp.sum(stamped) - i;
    }
    check(total === 6000 * (5 + 7 + 28), 'checksum');
    print('PASS: arm11-put-by-val-scratch');
}());
