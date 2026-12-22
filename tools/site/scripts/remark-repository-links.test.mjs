import assert from 'node:assert/strict';
import { resolve } from 'node:path';
import test from 'node:test';
import { docsRoot } from '../src/docs.mjs';
import { remarkRepositoryLinks } from '../src/remark-repository-links.mjs';
import { repository, repositoryBranch, sitePath } from '../src/site.mjs';

test('rewrites documentation links with canonical and legacy repository casing', () => {
  const rewrite = remarkRepositoryLinks({ base: sitePath, repository, branch: repositoryBranch });
  const target = 'docs/architecture/overview.md#public-headers';
  const otherBranch = `${repository}/blob/MAIN/${target}`;
  const links = [
    `${repository}/blob/main/${target}`,
    `${repository.toLowerCase()}/blob/main/${target}`,
    otherBranch,
  ];
  const tree = { children: links.map((url) => ({ type: 'link', url })) };

  rewrite(tree, { path: resolve(docsRoot, 'README.md') });

  assert.deepEqual(tree.children.map(({ url }) => url), [
    '/architecture/overview/#public-headers',
    '/architecture/overview/#public-headers',
    otherBranch,
  ]);
});
