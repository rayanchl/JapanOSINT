// The kit's Table: client sort (complete lists), controlled sort (paged lists
// sorted by the server), and the honest states (error is never an empty state).
import React from 'react';
import { describe, it, expect, vi, afterEach } from 'vitest';
import { render, cleanup, screen, fireEvent, within } from '@testing-library/react';
import { Table, sortRows } from '../kit.jsx';

afterEach(() => cleanup());

const COLS = [
  { key: 'name', header: 'Name', sortable: true },
  { key: 'n', header: 'Count', align: 'right', sortable: true },
];
const ROWS = [{ id: 'a', name: 'beta', n: 2 }, { id: 'b', name: 'alpha', n: null }, { id: 'c', name: 'gamma', n: 10 }];

const cellsOf = (col) => screen.getAllByRole('row').slice(1).map((r) => within(r).getAllByRole('cell')[col].textContent);

describe('Table', () => {
  it('sorts a complete list in the browser, missing values last both ways', () => {
    expect(sortRows(ROWS, COLS, { key: 'n', dir: 'asc' }).map((r) => r.id)).toEqual(['a', 'c', 'b']);
    expect(sortRows(ROWS, COLS, { key: 'n', dir: 'desc' }).map((r) => r.id)).toEqual(['c', 'a', 'b']);
    render(<Table columns={COLS} rows={ROWS} />);
    fireEvent.click(screen.getByRole('button', { name: /Name/ }));
    expect(cellsOf(0)).toEqual(['alpha', 'beta', 'gamma']);
    expect(screen.getByRole('columnheader', { name: /Name/ }).getAttribute('aria-sort')).toBe('ascending');
    fireEvent.click(screen.getByRole('button', { name: /Name/ }));
    expect(cellsOf(0)).toEqual(['gamma', 'beta', 'alpha']);
  });

  it('reports the sort to the caller and keeps the server order when controlled', () => {
    const onSortChange = vi.fn();
    render(<Table columns={COLS} rows={ROWS} sort={{ key: 'name', dir: 'asc' }} onSortChange={onSortChange} />);
    expect(cellsOf(0)).toEqual(['beta', 'alpha', 'gamma']);   // as the server sent them
    fireEvent.click(screen.getByRole('button', { name: /Count/ }));
    expect(onSortChange).toHaveBeenCalledWith({ key: 'n', dir: 'desc' });   // numeric column starts descending
    fireEvent.click(screen.getByRole('button', { name: /Name/ }));
    expect(onSortChange).toHaveBeenLastCalledWith({ key: 'name', dir: 'desc' });
  });

  it('renders an error as an error, not as an empty table', () => {
    render(<Table columns={COLS} rows={[]} error={new Error('HTTP 403')} errorTitle="Refused" empty="Nothing here." />);
    expect(screen.getByRole('alert').textContent).toMatch(/Refused/);
    expect(screen.queryByText('Nothing here.')).toBeNull();
  });

  it('shows loading, then empty', () => {
    const { rerender } = render(<Table columns={COLS} rows={[]} loading loadingLabel="Reading…" empty="Nothing here." />);
    expect(screen.getByText('Reading…')).toBeTruthy();
    rerender(<Table columns={COLS} rows={[]} empty="Nothing here." />);
    expect(screen.getByText('Nothing here.')).toBeTruthy();
  });

  it('opens an expanded row under a clicked row', () => {
    const Harness = () => {
      const [open, setOpen] = React.useState(null);
      return <Table columns={COLS} rows={ROWS} onRowClick={(r) => setOpen(r.id)} renderExpanded={(r) => (open === r.id ? <span>detail {r.id}</span> : null)} />;
    };
    render(<Harness />);
    fireEvent.click(screen.getByText('gamma'));
    expect(screen.getByText('detail c')).toBeTruthy();
  });
});
