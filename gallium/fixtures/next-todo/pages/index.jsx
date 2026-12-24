import Head from 'next/head';
import { useState } from 'react';

export default function Todos() {
  const [todos, setTodos] = useState([]);
  const [draft, setDraft] = useState('');
  const [editing, setEditing] = useState(null);

  function save(event) {
    event.preventDefault();
    const text = draft.trim();
    if (!text) return;

    if (editing === null) {
      setTodos([...todos, { text, done: false }]);
    } else {
      setTodos(todos.with(editing, { ...todos[editing], text }));
    }
    setEditing(null);
    setDraft('');
  }

  return (
    <main>
      <Head>
        <title>Next Todo</title>
        <link rel="icon" href="data:," />
      </Head>
      <h1>Todo list</h1>
      <form onSubmit={save}>
        <label>Todo <input autoComplete="off" value={draft}
          onChange={event => setDraft(event.target.value)} /></label>
        <button>{editing === null ? 'Add' : 'Save'}</button>
      </form>
      {todos.map((todo, index) => (
        <div key={index} className={todo.done ? 'done' : ''}>
          <span>{todo.done ? 'Done' : 'Open'}: {todo.text}</span>
          <button onClick={() => {
            setEditing(index);
            setDraft(todo.text);
          }}>Edit</button>
          <button onClick={() => setTodos(todos.with(index, { ...todo, done: !todo.done }))}>
            {todo.done ? 'Reopen' : 'Complete'}
          </button>
        </div>
      ))}
      <style>{`
        body { margin: 32px; background: #102238; color: white; font: 24px/48px sans-serif; }
        h1 { font-size: 36px; margin: 0 0 16px; }
        form, main > div { display: flex; gap: 16px; margin-bottom: 16px; }
        input, button { appearance: none; border: none; border-radius: 0; padding: 0 12px;
          font: inherit; background: white; color: #102238; }
        input { width: 300px; }
        button { background: #16b6ac; cursor: pointer; }
        :focus { outline: none; background: #ffb435; }
        span { width: 400px; overflow-wrap: anywhere; }
        .done span { background: #16b6ac; color: #102238; }
      `}</style>
    </main>
  );
}
