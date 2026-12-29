#pragma once
// Runs until *running becomes false. Call from the main thread after platInit().
void serverRun(volatile bool* running);
