const vscode = require('vscode');

function activate(context) {
    context.subscriptions.push(vscode.window.registerUriHandler({
        handleUri(uri) {
            if (uri.path !== '/new') return;
            const q = new URLSearchParams(uri.query);
            const exe = q.get('exe');
            const cwd = q.get('cwd') || undefined;
            if (!exe) return;
            const term = vscode.window.createTerminal({
                name: 'PolyShell',
                shellPath: exe,
                shellArgs: cwd ? ['--cwd=' + cwd] : [],
                cwd,
            });
            term.show();
        },
    }));
}

function deactivate() {}

module.exports = { activate, deactivate };
