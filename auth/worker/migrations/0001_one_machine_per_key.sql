-- Refuse migration if duplicate bindings exist; never silently discard one.
CREATE UNIQUE INDEX IF NOT EXISTS activations_one_machine ON activations (key_hash);
