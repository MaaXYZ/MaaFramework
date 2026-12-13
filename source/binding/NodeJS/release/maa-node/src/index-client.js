if (!globalThis.maa) {
    switch (`${process.platform}-${process.arch}`) {
        case 'win32-x64':
            globalThis.maa = require('@maaxyz/maa-node-win32-x64')
            break
        case 'win32-arm64':
            globalThis.maa = require('@maaxyz/maa-node-win32-arm64')
            break
        case 'linux-x64':
            globalThis.maa = require('@maaxyz/maa-node-linux-x64')
            break
        case 'linux-arm64':
            globalThis.maa = require('@maaxyz/maa-node-linux-arm64')
            break
        case 'darwin-x64':
            globalThis.maa = require('@maaxyz/maa-node-darwin-x64')
            break
        case 'darwin-arm64':
            globalThis.maa = require('@maaxyz/maa-node-darwin-arm64')
            break
        default:
            globalThis.maa = {}
            break
    }
}

// Older Node.js ESM releases have no synchronous builtin loader on process.
if (globalThis.maa.Tasker && !process.getBuiltinModule && !process.mainModule) {
    globalThis.maa.Tasker.prototype.add_sink[Symbol.for('maa.tasker.loadAsyncHooks')] = () => import('node:async_hooks')
}

module.exports = globalThis.maa
